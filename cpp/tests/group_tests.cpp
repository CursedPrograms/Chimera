// Layer group checks ported from PhotoCraft (crates/doc/src/lib.rs and crates/compose/src/tests.rs).
#include "doc.h"
#include "app.h"
#include "blend.h"
#include "text.h"
#include "stylewarp.h"
#include "lutfile.h"
#include "vector_trace.h"
#include "stylepresets.h"
#include "contours.h"
#include "psd.h"
#include <cmath>
#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <numeric>
#include <vector>

namespace LayerFxTests {
bool distancesAndBlurs(); bool gradientsAndLight(); bool bevelsMatchPhotoCraft(); bool glowsShadowsAndSatin();
bool strokeEmbossCountsInside(); bool compositesOverBackdrop(); bool chiselDistancesMatchPhotoCraft();
}
namespace App {
bool typeMoveDocumentEdge(ImGuiInputTextState* state, bool end, int cursor, int anchor, bool hadSelection, bool extend);
bool typeMoveVerticalCaret(ImGuiInputTextState* state, const std::string& text, int cursor, int selectionStart, int selectionEnd, int selectionAnchor, bool hadSelection, int direction, bool extend);
bool typeMoveEditorLineEdge(ImGuiInputTextState* state, const std::string& text, bool end, int cursor, int anchor, bool hadSelection, bool extend);
bool typeStepCharacterMetric(Text& text, size_t start, size_t end, int metric, float by, float dpi, float layerScaleY);
bool typeToggleCharacterStyle(Text& text, size_t start, size_t end, int styleIndex);
bool typeApplyEditorText(Text& text, const std::string& updated);
bool typeSetCharacterSize(Text& text, size_t start, size_t end, float size);
bool typeSetCharacterTracking(Text& text, size_t start, size_t end, float tracking);
bool typeSetCharacterFont(Text& text, size_t start, size_t end, const std::string& font);
bool typeSetParagraphStyle(Text& text, size_t start, size_t end, int property, float value);
bool typeSetCharacterMetricValue(Text& text, size_t start, size_t end, int metric, float value, float dpi, float layerScaleY);
int cropOptionKeyAction(bool pending, bool defaultFrame, bool dragging, bool shift, bool alt, bool ctrl, bool superKey, int key, bool& classicMode, bool& showArea);
bool cropShieldShowsOutside(bool showArea, bool classicMode);
bool cropHistoryRecord(std::vector<std::array<float,6>>& undo, std::vector<std::array<float,6>>& redo, const std::array<float,6>& before, const std::array<float,6>& after);
bool cropHistoryStep(std::vector<std::array<float,6>>& undo, std::vector<std::array<float,6>>& redo, bool isRedo, std::array<float,6>& current);
std::array<std::string,3> cropFrontImageFields(int width, int height, float dpi, bool resolutionCm);
bool cropFrontImageKeyAllowed(bool cropTool, bool dragging, bool textInput, bool shift, bool alt, bool ctrl, bool superKey);
bool cropRestoreFrameState(bool& pending, bool& dismissed, std::array<float,4>& rect, float width, float height);
bool typeMoveWordCaret(ImGuiInputTextState* state, const std::string& text, int cursor, int anchor, bool hadSelection, bool forward, bool extend);
bool typeWordNavigationShortcut(bool ctrl, bool alt, bool shift, bool mac, bool super);
bool typeDocumentNavigationShortcut(bool ctrl, bool alt, bool mac, bool super);
bool pathSelectionCombine(Doc& target, const BezierPath& path, float feather, bool antiAliased, int mode);
bool pathFillApply(Doc& target, const BezierPath& path, const uint8_t rgba[4], float opacity, int blend, float feather, bool antiAliased);
bool pathStrokeApply(Doc& target, const BezierPath& path, int tool, float size, float hardness, float opacity,
                     const uint8_t rgb[3], float strength, bool simulatePressure);
float pathStrokePressureAt(double progress);
bool customShapeFitPath(const BezierPath& source, float x0, float y0, float x1, float y1, bool keepRatio, BezierPath& result);
bool typePrepareModifiedDelete(ImGuiInputTextState* state, const std::string& text, bool backspace, bool ctrl, bool alt, bool mac, bool super);
bool typeApplyClickSelection(ImGuiInputTextState* state, const std::string& text, unsigned count);
unsigned typeNextClickCount(unsigned previous, unsigned imguiCount);
int typePathTargetKind(const Doc& source, float x, float y, bool vertical, float viewZoom, int* outShapeLayer = nullptr);
int typeHoverPathTargetKind(const Doc& source, float x, float y, bool vertical, bool isMask, bool editing,
                            bool boxDragging, float dragStartX, float dragStartY, float viewZoom, bool shift);
}

static Layer solidLayer(const Doc& d, const char* name, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    Layer layer = emptyLayer(d, name);
    for (size_t i = 0; i < layer.img.px.size(); i += 4) {
        layer.img.px[i] = r; layer.img.px[i + 1] = g; layer.img.px[i + 2] = b; layer.img.px[i + 3] = a;
    }
    return layer;
}

// PhotoCraft's group opacity applies once to the finished children, not once to each child.
static bool groupOpacityAppliesOnce() {
    Doc d = newDoc(2, 2, false);
    d.layers.push_back(solidLayer(d, "red", 255, 0, 0));
    d.layers.push_back(solidLayer(d, "blue", 0, 0, 255));
    if (!groupLayers(d, {1, 2})) return false;
    d.groups.back().opacity = 0.5f;
    Image out; composite(d, out, {0, 0, d.w, d.h}, false);
    const uint8_t* p = out.at(0, 0);
    return p[0] == 0 && p[1] == 0 && p[2] == 255 && p[3] >= 127 && p[3] <= 128;
}

// A group mask is applied to the isolated result after its children composite.
static bool groupMaskRestrictsComposite() {
    Doc d = newDoc(2, 1, false);
    d.layers.push_back(solidLayer(d, "red", 255, 0, 0));
    d.layers.push_back(solidLayer(d, "blue", 0, 0, 255));
    if (!groupLayers(d, {1, 2})) return false;
    LayerGroup& group = d.groups.back();
    group.hasMask = true;
    group.mask = {255, 0};
    Image out; composite(d, out, {0, 0, d.w, d.h}, false);
    return out.at(0, 0)[3] == 255 && out.at(1, 0)[3] == 0;
}

// A group must contain one contiguous selection in the current flat stack representation.
static bool rejectsNonContiguousSelection() {
    Doc d = newDoc(1, 1, false);
    d.layers.push_back(solidLayer(d, "a", 255, 0, 0));
    d.layers.push_back(solidLayer(d, "b", 0, 255, 0));
    d.layers.push_back(solidLayer(d, "c", 0, 0, 255));
    return !groupLayers(d, {1, 3}) && d.groups.empty();
}

// PhotoCraft's groups_walk_and_paths: each layer path is its sibling index at every depth.
static bool nestedGroupsWalkAndLock() {
    Doc d = newDoc(1, 1, false);
    d.layers.push_back(solidLayer(d, "a", 255, 0, 0));
    d.layers.push_back(solidLayer(d, "b", 0, 0, 255));
    if (!groupLayers(d, {1, 2})) return false;
    const int outer = d.groups.back().id;
    if (!groupLayers(d, {1, 2})) return false;
    const int inner = d.groups.back().id;
    d.groups[0].locked = true;
    const auto walk = layerTreeWalk(d);
    const auto path = layerPath(d, 1);
    const bool treeOk = maxGroupDepth(d) == 2 && walk.size() == 5 && !walk[0].group && walk[1].group && walk[1].id == outer &&
                        walk[2].group && walk[2].id == inner && path == std::vector<int>({1, 0, 0}) &&
                        groupPath(d, outer) == std::vector<int>({1}) && groupPath(d, inner) == std::vector<int>({1, 0}) && groupLocked(d, inner);
    LayerGroup empty; empty.id = 99; d.groups.push_back(empty);
    return treeOk && maxGroupDepth(d) == 2;
}

// PhotoCraft's isolated_group_differs_from_pass_through: Multiply sees the document below only in pass-through mode.
static bool groupPassThroughAndIsolation() {
    auto render = [](bool passThrough) {
        Doc d = newDoc(1, 1, false);
        d.layers[0] = solidLayer(d, "gray backdrop", 128, 128, 128);
        d.layers.push_back(solidLayer(d, "gray multiply", 128, 128, 128));
        d.layers[1].blend = BM_Multiply;
        if (!groupLayers(d, {1})) return Image();
        d.groups.back().passThrough = passThrough;
        Image out; composite(d, out, {0, 0, 1, 1}, false); return out;
    };
    const Image pass = render(true), isolated = render(false);
    return pass.w == 1 && isolated.w == 1 && pass.at(0, 0)[0] < 70 && isolated.at(0, 0)[0] > 115 && isolated.at(0, 0)[0] < 140;
}

// A clipped layer above a group clips against the group's composite alpha, not its top child's alpha.
static bool clippingUsesGroupComposite() {
    Doc d = newDoc(2, 1, false);
    d.layers.push_back(solidLayer(d, "left", 255, 0, 0)); d.layers[1].img.at(1, 0)[3] = 0;
    d.layers.push_back(solidLayer(d, "right", 0, 0, 255)); d.layers[2].img.at(0, 0)[3] = 0;
    if (!groupLayers(d, {1, 2})) return false;
    d.layers.push_back(solidLayer(d, "clipped", 0, 255, 0)); d.layers.back().clip = true;
    Image out; composite(d, out, {0, 0, 2, 1}, false);
    return out.at(0, 0)[1] == 255 && out.at(1, 0)[1] == 255;
}

// Group parent links, pass-through mode, locks and paths survive a project round trip.
static bool nestedGroupRoundTrip() {
    Doc d = newDoc(1, 1, false);
    d.layers.push_back(solidLayer(d, "a", 255, 0, 0)); d.layers.push_back(solidLayer(d, "b", 0, 0, 255));
    if (!groupLayers(d, {1, 2}) || !groupLayers(d, {1, 2})) return false;
    d.groups[0].locked = true;
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "chimera-group-tree-selftest.chimera";
    std::string error; Doc loaded;
    const bool ok = saveProject(d, path.u8string(), error) && openDoc(path.u8string(), loaded, error);
    std::error_code ec; std::filesystem::remove(path, ec);
    return ok && loaded.groups.size() == 2 && maxGroupDepth(loaded) == 2 && loaded.groups[1].parentId == loaded.groups[0].id &&
           loaded.groups[0].locked && loaded.layers[1].groupId == loaded.groups[1].id && layerPath(loaded, 1) == std::vector<int>({1, 0, 0});
}

// after PhotoCraft (crates/doc/src/vector.rs NamedPath): saved paths, work paths and clipping settings persist.
static bool namedPathsAndWorkPathSurviveProjectRoundTrip() {
    Doc d = newDoc(12, 10, false);
    Knot a; a.ax = 1.25f; a.ay = 2.5f; a.ix = 0.5f; a.iy = 2.0f; a.ox = 3.0f; a.oy = 2.75f; a.smooth = true;
    Knot b; b.ax = 8.0f; b.ay = 7.0f; b.ix = 6.5f; b.iy = 8.0f; b.ox = 9.0f; b.oy = 6.0f;
    Subpath subpath; subpath.closed = true; subpath.op = PATH_EXCLUDE; subpath.knots = {a, b};
    d.paths.push_back({"Cutout", {subpath}});
    Subpath work; work.knots = {b, a};
    d.workPath.push_back(work);
    d.clippingPath = {"Cutout", 1.25f};
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "chimera-named-paths-selftest.chimera";
    std::string error; Doc loaded;
    const bool ok = saveProject(d, file.u8string(), error) && openDoc(file.u8string(), loaded, error);
    std::error_code ec; std::filesystem::remove(file, ec);
    return ok && loaded.paths.size() == 1 && loaded.paths[0].name == "Cutout" && loaded.paths[0].path.size() == 1 &&
           loaded.paths[0].path[0].closed && loaded.paths[0].path[0].op == PATH_EXCLUDE &&
           loaded.paths[0].path[0].knots.size() == 2 && loaded.paths[0].path[0].knots[0].smooth &&
           loaded.paths[0].path[0].knots[0].ax == a.ax && loaded.paths[0].path[0].knots[0].ix == a.ix &&
           loaded.paths[0].path[0].knots[0].ox == a.ox && loaded.workPath.size() == 1 &&
           loaded.workPath[0].knots.size() == 2 && loaded.workPath[0].knots[0].ax == b.ax &&
           loaded.clippingPath.name == "Cutout" && loaded.clippingPath.flatness == 1.25f;
}

static bool namedPathCommandsFollowPhotoshopRules() {
    Doc d = newDoc(8, 8, false);
    Knot a; a.ax = a.ix = a.ox = 1; a.ay = a.iy = a.oy = 2;
    Knot b; b.ax = b.ix = b.ox = 6; b.ay = b.iy = b.oy = 5;
    Subpath subpath; subpath.knots = {a, b}; d.workPath = {subpath};
    std::string err;
    if (!saveWorkPath(d, "Path 1", err) || !d.workPath.empty() || d.paths.size() != 1) return false;
    if (saveWorkPath(d, "Path 2", err) || duplicateSavedPath(d, "missing", "Copy", err) ||
        duplicateSavedPath(d, "Path 1", "Path 1", err) || setClippingPath(d, "Path 1", 101, err)) return false;
    if (!duplicateSavedPath(d, "Path 1", "Path 1 copy 1", err) || d.paths.size() != 2 ||
        d.paths[1].path.size() != 1 || d.paths[1].path[0].knots[1].ax != d.paths[0].path[0].knots[1].ax ||
        !setClippingPath(d, "Path 1", 12.5f, err)) return false;
    if (!renameSavedPath(d, "Path 1", "Cutout", err) || d.clippingPath.name != "Cutout" ||
        renameSavedPath(d, "Path 1 copy 1", "Cutout", err) || !deletePath(d, "Path 1 copy 1", err)) return false;
    if (!deletePath(d, "Cutout", err) || !d.paths.empty() || !d.clippingPath.name.empty()) return false;
    return !deletePath(d, "not there", err) && !saveWorkPath(d, "work", err) &&
           setClippingPath(d, "Cutout", 0, err) == false;
}

static BezierPath rectangularPath(float x0, float y0, float x1, float y1) {
    Subpath subpath; subpath.closed = true;
    const std::array<std::array<float, 2>, 4> points = {{{x0,y0}, {x1,y0}, {x1,y1}, {x0,y1}}};
    for (const auto& point : points) {
        Knot knot; knot.ax = knot.ix = knot.ox = point[0]; knot.ay = knot.iy = knot.oy = point[1];
        subpath.knots.push_back(knot);
    }
    return {subpath};
}

// after PhotoCraft (crates/doc/src/vector.rs VectorMask): path coverage, density, feather, persistence and rasterization.
static bool vectorMaskRendersSavesAndRasterizes() {
    Doc d = newDoc(12, 10, false);
    d.layers[0] = solidLayer(d, "colour", 210, 80, 35);
    Layer& layer = d.layers[0];
    layer.hasVectorMask = true;
    layer.vectorMaskPath = rectangularPath(3, 2, 9, 8);
    layer.vectorMaskDensity = 0.8f;
    layer.vectorMaskFeather = 1.0f;
    layer.vectorMaskLinked = false;
    if (!rebuildVectorMask(layer, d.w, d.h)) return false;
    Image rendered;
    composite(d, rendered, {0, 0, d.w, d.h}, false);
    if (rendered.at(5, 5)[3] < 250 || rendered.at(0, 0)[3] >= 100 ||
        layer.vectorMaskRaster[(size_t)5 * d.w + 2] == 0 ||
        layer.vectorMaskRaster[(size_t)5 * d.w + 2] >= 255) {
        fprintf(stderr, "vector-mask render values: center=%u outside=%u edge=%u\n", rendered.at(5, 5)[3],
                rendered.at(0, 0)[3], layer.vectorMaskRaster[(size_t)5 * d.w + 2]);
        return false;
    }
    layer.vectorMaskInverted = true;
    if (!rebuildVectorMask(layer, d.w, d.h)) return false;
    Image inverted;
    composite(d, inverted, {0, 0, d.w, d.h}, false);
    if (inverted.at(5, 5)[3] >= 100 || inverted.at(0, 0)[3] <= 150) return false;

    const std::filesystem::path file = std::filesystem::temp_directory_path() / "chimera-vector-mask-selftest.chimera";
    std::string error;
    Doc loaded;
    const bool saved = saveProject(d, file.u8string(), error) && openDoc(file.u8string(), loaded, error);
    std::error_code ec;
    std::filesystem::remove(file, ec);
    if (!saved || !loaded.layers[0].hasVectorMask || loaded.layers[0].vectorMaskLinked != layer.vectorMaskLinked ||
        !loaded.layers[0].vectorMaskInverted ||
        std::abs(loaded.layers[0].vectorMaskDensity - 0.8f) > 0.001f ||
        std::abs(loaded.layers[0].vectorMaskFeather - 1.0f) > 0.001f ||
        loaded.layers[0].vectorMaskPath.size() != layer.vectorMaskPath.size()) {
        fprintf(stderr, "vector-mask roundtrip: saved=%d err=%s has=%d linked=%d/%d density=%f feather=%f paths=%zu/%zu\n",
                saved, error.c_str(), loaded.layers.empty() ? 0 : loaded.layers[0].hasVectorMask,
                loaded.layers.empty() ? 0 : loaded.layers[0].vectorMaskLinked, layer.vectorMaskLinked,
                loaded.layers.empty() ? -1.0f : loaded.layers[0].vectorMaskDensity,
                loaded.layers.empty() ? -1.0f : loaded.layers[0].vectorMaskFeather,
                loaded.layers.empty() ? 0 : loaded.layers[0].vectorMaskPath.size(), layer.vectorMaskPath.size());
        return false;
    }
    Image roundTrip;
    composite(loaded, roundTrip, {0, 0, loaded.w, loaded.h}, false);
    if (roundTrip.at(0, 0)[3] != inverted.at(0, 0)[3] || roundTrip.at(5, 5)[3] != inverted.at(5, 5)[3]) return false;
    loaded.layers[0].vectorMaskOn = false;
    Image disabled;
    composite(loaded, disabled, {0, 0, loaded.w, loaded.h}, false);
    if (disabled.at(0, 0)[3] != 255) return false;
    loaded.layers[0].vectorMaskOn = true;
    if (!rasterizeVectorMask(loaded.layers[0]) || loaded.layers[0].hasVectorMask) return false;
    Image rasterized;
    composite(loaded, rasterized, {0, 0, loaded.w, loaded.h}, false);
    return loaded.layers[0].hasMask && rasterized.at(0, 0)[3] == roundTrip.at(0, 0)[3] &&
           rasterized.at(5, 5)[3] == roundTrip.at(5, 5)[3];
}

static bool linkedVectorMasksMoveWithTheirLayer() {
    Doc d = newDoc(12, 10, false);
    Layer& layer = d.layers[0];
    layer.img = Image(12, 10);
    layer.hasVectorMask = true;
    layer.vectorMaskPath = rectangularPath(2, 2, 8, 8);
    if (!rebuildVectorMask(layer, d.w, d.h)) return false;
    const Knot original = layer.vectorMaskPath[0].knots[0];
    if (!moveLayerContents(d, layer, 3, 1) || layer.x != 3 || layer.y != 1 ||
        layer.vectorMaskPath[0].knots[0].ax != original.ax + 3 ||
        layer.vectorMaskPath[0].knots[0].ay != original.ay + 1) return false;
    layer.vectorMaskLinked = false;
    const Knot unlinked = layer.vectorMaskPath[0].knots[0];
    return moveLayerContents(d, layer, 2, 2) && layer.x == 5 && layer.y == 3 &&
           layer.vectorMaskPath[0].knots[0].ax == unlinked.ax &&
           layer.vectorMaskPath[0].knots[0].ay == unlinked.ay;
}

static bool vectorMaskPathUndoRedoRestoresRaster() {
    Doc d = newDoc(12, 10, false);
    Layer& layer = d.layers[0];
    layer.hasVectorMask = true;
    layer.vectorMaskPath = rectangularPath(2, 2, 8, 8);
    if (!rebuildVectorMask(layer, d.w, d.h)) return false;
    const auto originalRaster = layer.vectorMaskRaster;
    const float originalX = layer.vectorMaskPath[0].knots[0].ax;
    History history;
    history.push(d, "Move Vector Mask Anchor");
    layer.vectorMaskPath[0].knots[0].ax += 2;
    if (!rebuildVectorMask(layer, d.w, d.h)) return false;
    history.doUndo(d);
    if (d.layers[0].vectorMaskPath[0].knots[0].ax != originalX ||
        d.layers[0].vectorMaskRaster != originalRaster) return false;
    history.doRedo(d);
    return d.layers[0].vectorMaskPath[0].knots[0].ax == originalX + 2 &&
           d.layers[0].vectorMaskRaster != originalRaster;
}

static bool emptyVectorMasksRevealEverything() {
    Layer layer;
    layer.img = Image(3, 2);
    layer.hasVectorMask = true;
    if (!rebuildVectorMask(layer, 3, 2) ||
        !std::all_of(layer.vectorMaskRaster.begin(), layer.vectorMaskRaster.end(), [](uint8_t v) { return v == 255; })) return false;
    layer.vectorMaskInverted = true;
    return rebuildVectorMask(layer, 3, 2) &&
           std::all_of(layer.vectorMaskRaster.begin(), layer.vectorMaskRaster.end(), [](uint8_t v) { return v == 0; });
}

static bool addVectorMaskConvertsBackgroundAndUndoesAsOneStep() {
    Doc d = newDoc(12, 10, true);
    const BezierPath path = rectangularPath(2, 2, 8, 8);
    History history;
    history.push(d, "Add Vector Mask");
    std::string error;
    if (!addVectorMaskFromPath(d, path, error)) return false;
    if (d.cur().name != "Layer 0" || !d.cur().hasVectorMask || !d.cur().vectorMaskOn ||
        !d.cur().vectorMaskLinked || d.cur().vectorMaskInverted ||
        d.cur().vectorMaskPath.size() != path.size() ||
        d.cur().vectorMaskPath[0].knots[0].ax != path[0].knots[0].ax ||
        d.cur().vectorMaskDensity != 1.0f || d.cur().vectorMaskFeather != 0.0f) return false;
    history.doUndo(d);
    if (d.cur().name != "Background" || d.cur().hasVectorMask) return false;
    Doc shapes = newDoc(12, 10, false);
    Shape shape; shape.kind = SHAPE_RECT; shape.x0 = 1; shape.y0 = 1; shape.x1 = 9; shape.y1 = 8;
    addShapeLayer(shapes, shape, Fill());
    return !addVectorMaskFromPath(shapes, path, error) && !error.empty() && !shapes.cur().hasVectorMask;
}

// after PhotoCraft (crates/engine/src/cmd/edit_menu_cmds/presets.rs define_custom_shape)
static bool customShapePresetsFitAndPreserveBezierGeometry() {
    const BezierPath original = rectangularPath(10, 20, 20, 40);
    BezierPath fitted;
    if (!App::customShapeFitPath(original, 30, 40, 130, 140, false, fitted) ||
        fitted.size() != 1 || fitted[0].knots.size() != 4 ||
        fitted[0].knots[0].ax != 30 || fitted[0].knots[0].ay != 40 ||
        fitted[0].knots[2].ax != 130 || fitted[0].knots[2].ay != 140 ||
        !fitted[0].closed) return false;
    BezierPath proportional;
    if (!App::customShapeFitPath(original, 0, 0, 100, 100, true, proportional) ||
        proportional[0].knots[0].ax != 25 || proportional[0].knots[0].ay != 0 ||
        proportional[0].knots[2].ax != 75 || proportional[0].knots[2].ay != 100) return false;
    if (App::customShapeFitPath({}, 0, 0, 20, 20, false, fitted) ||
        !App::customShapeFitPath(rectangularPath(5, 5, 5, 20), 0, 0, 20, 20, false, fitted)) return false;
    return std::all_of(fitted[0].knots.begin(), fitted[0].knots.end(), [](const Knot& knot) { return knot.ax == 0; });
}

// after PhotoCraft (crates/ui-egui/src/canvas/canvas_tool_menu.rs): right-click targets path outlines.
static bool canvasPathContextHitUsesOutlineAndScreenTolerance() {
    const BezierPath closed = rectangularPath(4, 4, 12, 12);
    Knot a; a.ax = a.ix = a.ox = 0; a.ay = a.iy = a.oy = 0;
    Knot b; b.ax = b.ix = b.ox = 10; b.ay = b.iy = b.oy = 0;
    const BezierPath open = {Subpath{{a, b}, false, PATH_COMBINE}};
    return App::pathContextHit(closed, 8, 4, 1, 2) &&
           !App::pathContextHit(closed, 8, 8, 1, 2) &&
           App::pathContextHit(open, 5, 1, 2, 2) &&
           !App::pathContextHit(open, 5, 1.1f, 2, 2) &&
           !App::pathContextHit(open, 5, 0, 0, 2);
}

// after PhotoCraft (crates/doc/src/vector.rs PathOp): component operations preserve holes and overlap semantics.
static bool pathComponentsRespectBooleanOperations() {
    BezierPath base = rectangularPath(2, 2, 20, 20);
    BezierPath overlap = rectangularPath(10, 10, 28, 28);
    std::vector<float> coverage;
    base[0].op = PATH_COMBINE;
    overlap[0].op = PATH_SUBTRACT;
    pathCoverage({base[0], overlap[0]}, 32, 32, coverage);
    if (coverage[5 * 32 + 5] < 0.99f || coverage[15 * 32 + 15] > 0.01f) return false;
    overlap[0].op = PATH_INTERSECT;
    pathCoverage({base[0], overlap[0]}, 32, 32, coverage);
    if (coverage[15 * 32 + 15] < 0.99f || coverage[5 * 32 + 5] > 0.01f) return false;
    overlap[0].op = PATH_EXCLUDE;
    pathCoverage({base[0], overlap[0]}, 32, 32, coverage);
    if (coverage[5 * 32 + 5] < 0.99f || coverage[15 * 32 + 15] > 0.01f || coverage[25 * 32 + 25] < 0.99f) return false;
    BezierPath ring = {base[0], rectangularPath(6, 6, 16, 16)[0]};
    ring[1].op = PATH_JOIN;
    pathCoverage(ring, 32, 32, coverage);
    return coverage[5 * 32 + 5] > 0.99f && coverage[10 * 32 + 10] < 0.01f;
}

// after PhotoCraft (crates/ui-egui/src/tools/path_components.rs component_at and move_selected)
static bool pathComponentsCanBePickedAndMoved() {
    BezierPath path = rectangularPath(2, 2, 20, 20);
    BezierPath front = rectangularPath(10, 10, 28, 28);
    front[0].op = PATH_SUBTRACT;
    path.push_back(front[0]);
    if (App::pathComponentAt(path, 5, 5, 1, 0) != 0 ||
        App::pathComponentAt(path, 15, 15, 1, 0) != 1 ||
        App::pathComponentAt(path, 31, 31, 1, 0) != -1) return false;
    const BezierPath before = path;
    if (!App::movePathComponents(path, {1}, 3, -4) ||
        path[0].knots[0].ax != before[0].knots[0].ax ||
        path[1].knots[0].ax != before[1].knots[0].ax + 3 ||
        path[1].knots[0].ay != before[1].knots[0].ay - 4 ||
        path[1].op != PATH_SUBTRACT) return false;
    BezierPath joined = {before[0], rectangularPath(6, 6, 16, 16)[0]};
    joined[1].op = PATH_JOIN;
    return App::movePathComponents(joined, {0}, 2, 5) &&
           joined[0].knots[0].ax == before[0].knots[0].ax + 2 &&
           joined[1].knots[0].ay == 11 &&
           !App::movePathComponents(path, {0, 99}, 1, 1);
}

// after PhotoCraft (crates/ui-egui/src/tools/move_mods.rs alt-drag duplicate gesture)
static bool pathComponentsCanBeCopiedForAltDrag() {
    BezierPath path = rectangularPath(2, 2, 20, 20);
    BezierPath inner = rectangularPath(6, 6, 16, 16);
    inner[0].op = PATH_JOIN;
    path.push_back(inner[0]);
    BezierPath front = rectangularPath(10, 10, 28, 28);
    front[0].op = PATH_SUBTRACT;
    path.push_back(front[0]);
    const BezierPath before = path;
    std::vector<int> copies;
    if (!App::copyPathComponents(path, {2, 0}, copies) || copies != std::vector<int>{3, 5} || path.size() != 6 ||
        path[3].op != PATH_COMBINE || path[4].op != PATH_JOIN || path[5].op != PATH_SUBTRACT ||
        path[3].knots[0].ax != before[0].knots[0].ax || path[4].knots[0].ay != before[1].knots[0].ay ||
        path[5].knots[0].ax != before[2].knots[0].ax) return false;
    if (!App::movePathComponents(path, copies, 7, 9) ||
        path[0].knots[0].ax != before[0].knots[0].ax ||
        path[3].knots[0].ax != before[0].knots[0].ax + 7 ||
        path[4].knots[0].ay != before[1].knots[0].ay + 9 ||
        path[5].knots[0].ax != before[2].knots[0].ax + 7) return false;
    const size_t size = path.size();
    return !App::copyPathComponents(path, {1, 0}, copies) && path.size() == size && copies.empty();
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/shape.rs bake_path)
static bool pathComponentsMergeTheirCoverage() {
    BezierPath path = rectangularPath(10, 10, 60, 60);
    BezierPath hole = rectangularPath(25, 25, 45, 45);
    hole[0].op = PATH_SUBTRACT;
    path.push_back(hole[0]);
    BezierPath island = rectangularPath(65, 10, 75, 20);
    path.push_back(island[0]);
    BezierPath merged;
    std::string error;
    if (!App::mergePathComponents(path, 0.1, merged, error) || !error.empty() || merged.size() < 2 ||
        merged.front().op != PATH_COMBINE) return false;
    std::vector<float> originalCoverage, mergedCoverage;
    pathCoverage(path, 80, 80, originalCoverage);
    pathCoverage(merged, 80, 80, mergedCoverage);
    if (originalCoverage.size() != mergedCoverage.size()) return false;
    for (const auto& point : {std::array<int, 2>{15, 15}, {35, 35}, {55, 55}, {70, 15}, {5, 5}}) {
        const size_t index = (size_t)point[1] * 80 + point[0];
        if (std::fabs(originalCoverage[index] - mergedCoverage[index]) > 0.1f) return false;
    }
    BezierPath open = path;
    open[1].closed = false;
    if (App::mergePathComponents(open, 0.1, merged, error) || error.empty()) return false;
    return App::mergePathComponents({}, 0.1, merged, error) && merged.empty() && error.empty();
}

// after PhotoCraft (crates/ui-egui/src/tools/path_components.rs component selection)
static bool pathComponentsCanBeArrangedAsUnits() {
    BezierPath source = rectangularPath(2, 2, 12, 12);
    BezierPath joined = rectangularPath(4, 4, 8, 8);
    joined[0].op = PATH_JOIN;
    source.push_back(joined[0]);
    BezierPath second = rectangularPath(20, 2, 30, 12);
    second[0].op = PATH_SUBTRACT;
    source.push_back(second[0]);
    BezierPath third = rectangularPath(40, 2, 50, 12);
    third[0].op = PATH_INTERSECT;
    source.push_back(third[0]);
    auto apply = [&](App::PathArrange action, std::vector<int> selection, std::vector<int> expectedHeads,
                     std::vector<int> expectedOps, std::vector<float> expectedXs) {
        BezierPath path = source;
        std::vector<int> arranged;
        if (!App::arrangePathComponents(path, selection, action, arranged) || arranged != expectedHeads ||
            path.size() != expectedOps.size() || path.size() != expectedXs.size()) return false;
        for (size_t i = 0; i < path.size(); ++i)
            if (path[i].op != expectedOps[i] || path[i].knots[0].ax != expectedXs[i]) return false;
        return true;
    };
    return apply(App::PATH_BRING_FORWARD, {0}, {1}, {PATH_SUBTRACT, PATH_COMBINE, PATH_JOIN, PATH_INTERSECT}, {20, 2, 4, 40}) &&
           apply(App::PATH_SEND_BACKWARD, {3}, {2}, {PATH_COMBINE, PATH_JOIN, PATH_INTERSECT, PATH_SUBTRACT}, {2, 4, 40, 20}) &&
           apply(App::PATH_SEND_TO_BACK, {3}, {0}, {PATH_INTERSECT, PATH_COMBINE, PATH_JOIN, PATH_SUBTRACT}, {40, 2, 4, 20}) &&
           apply(App::PATH_BRING_TO_FRONT, {0}, {2}, {PATH_SUBTRACT, PATH_INTERSECT, PATH_COMBINE, PATH_JOIN}, {20, 40, 2, 4}) &&
           apply(App::PATH_REVERSE_COMPONENTS, {2}, {1}, {PATH_INTERSECT, PATH_SUBTRACT, PATH_COMBINE, PATH_JOIN}, {40, 20, 2, 4});
}

// after PhotoCraft (crates/ui-egui/src/tools/path_components.rs selected components)
static bool selectedPathComponentsAlignAndDistribute() {
    BezierPath source = rectangularPath(10, 10, 20, 20);
    BezierPath middle = rectangularPath(35, 30, 55, 50);
    middle[0].op = PATH_SUBTRACT;
    source.push_back(middle[0]);
    BezierPath last = rectangularPath(100, 0, 110, 10);
    last[0].op = PATH_INTERSECT;
    source.push_back(last[0]);
    BezierPath untouched = rectangularPath(150, 150, 160, 160);
    source.push_back(untouched[0]);
    const auto near = [](float actual, float expected) { return std::fabs(actual - expected) < 0.001f; };
    auto applyAlign = [&](App::PathAlign align, std::array<float, 3> lefts, std::array<float, 3> tops) {
        BezierPath path = source;
        if (!App::alignPathComponents(path, {0, 1, 2}, align)) return false;
        for (size_t i = 0; i < lefts.size(); ++i)
            if (!near(path[i].knots[0].ax, lefts[i]) || !near(path[i].knots[0].ay, tops[i])) return false;
        return near(path[3].knots[0].ax, 150) && path[0].op == PATH_COMBINE &&
               path[1].op == PATH_SUBTRACT && path[2].op == PATH_INTERSECT;
    };
    auto applyDistribute = [&](App::PathDistribute distribution, std::array<float, 3> lefts) {
        BezierPath path = source;
        if (!App::distributePathComponents(path, {0, 1, 2}, distribution)) return false;
        for (size_t i = 0; i < lefts.size(); ++i)
            if (!near(path[i].knots[0].ax, lefts[i])) return false;
        return near(path[3].knots[0].ax, 150);
    };
    BezierPath fewer = source;
    BezierPath vertical = source;
    return applyAlign(App::PATH_ALIGN_LEFT, {10, 10, 10}, {10, 30, 0}) &&
           applyAlign(App::PATH_ALIGN_HORIZONTAL_CENTERS, {55, 50, 55}, {10, 30, 0}) &&
           applyAlign(App::PATH_ALIGN_TOP, {10, 35, 100}, {0, 0, 0}) &&
           applyAlign(App::PATH_ALIGN_VERTICAL_CENTERS, {10, 35, 100}, {20, 15, 20}) &&
           applyDistribute(App::PATH_DISTRIBUTE_HORIZONTAL_CENTERS, {10, 50, 100}) &&
           applyDistribute(App::PATH_DISTRIBUTE_LEFT, {10, 55, 100}) &&
           App::distributePathComponents(vertical, {0, 1, 2}, App::PATH_DISTRIBUTE_VERTICAL_CENTERS) &&
           near(vertical[0].knots[0].ay, 17.5f) && near(vertical[1].knots[0].ay, 30) && near(vertical[2].knots[0].ay, 0) &&
           !App::distributePathComponents(fewer, {0, 1}, App::PATH_DISTRIBUTE_LEFT) &&
           !App::alignPathComponents(fewer, {0, 99}, App::PATH_ALIGN_LEFT);
}

// after PhotoCraft (crates/ui-egui/src/tools/transform_tool/tests.rs free_transform_moves_the_selected_path_not_pixels)
static bool pathTransformMovesAnchorsAndHandlesAroundItsCenter() {
    BezierPath path = rectangularPath(10, 10, 30, 20);
    path[0].knots[0].ox = 15; path[0].knots[0].oy = 12;
    if (!App::transformPath(path, 2, 1, 90) ||
        std::fabs(path[0].knots[0].ax - 25) > 0.001f || std::fabs(path[0].knots[0].ay + 5) > 0.001f ||
        std::fabs(path[0].knots[0].ox - 23) > 0.001f || std::fabs(path[0].knots[0].oy - 5) > 0.001f ||
        path[0].knots[0].smooth) return false;
    const BezierPath before = path;
    BezierPath empty;
    return !App::transformPath(path, 0, 1, 0) && path[0].knots[0].ax == before[0].knots[0].ax &&
           !App::transformPath(path, 1, 1, 1e7f) && path[0].knots[0].ax == before[0].knots[0].ax &&
           !App::transformPath(empty, 1, 1, 0);
}

// after PhotoCraft (crates/ui-egui/src/tools/transform_tool/commit.rs path.transform quad)
static bool pathTransformQuadMapsBezierControlsAndRejectsFolds() {
    BezierPath source = rectangularPath(10, 10, 30, 20);
    source[0].knots[0].ox = 15; source[0].knots[0].oy = 12;
    BezierPath affine;
    const std::array<std::array<float, 2>, 4> scaled = {{{20, 30}, {60, 30}, {60, 50}, {20, 50}}};
    if (!App::transformPathQuad(source, scaled, affine) ||
        std::fabs(affine[0].knots[0].ax - 20) > 0.001f || std::fabs(affine[0].knots[0].ay - 30) > 0.001f ||
        std::fabs(affine[0].knots[0].ox - 30) > 0.001f || std::fabs(affine[0].knots[0].oy - 34) > 0.001f) return false;
    BezierPath perspective;
    const std::array<std::array<float, 2>, 4> distorted = {{{10, 10}, {50, 10}, {45, 40}, {15, 40}}};
    if (!App::transformPathQuad(source, distorted, perspective) ||
        std::fabs(perspective[0].knots[0].ax - 10) > 0.001f || std::fabs(perspective[0].knots[1].ax - 50) > 0.001f ||
        std::fabs(perspective[0].knots[2].ay - 40) > 0.001f) return false;
    const BezierPath before = perspective;
    const std::array<std::array<float, 2>, 4> folded = {{{10, 10}, {50, 40}, {50, 10}, {10, 40}}};
    return !App::transformPathQuad(source, folded, perspective) &&
           perspective[0].knots[0].ax == before[0].knots[0].ax &&
           !App::transformPathQuad({}, scaled, affine);
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen_resume.rs pen_resume_on_undo, pen_finish_on_redo)
static bool penFinishUndoRedoKeepsItsPathTarget() {
    auto verify = [](Doc d, const std::string& target) {
        History history;
        std::vector<App::PenFinishRecord> records;
        if (!App::recordPenFinish(d, history, records, target, 0, 27, "Finish Path", true)) return false;
        const int targetLayer = d.active;
        if (records.back().layer >= 0 && d.layers.size() > 1)
            d.active = targetLayer == 0 ? 1 : 0;
        std::string activeTarget;
        int subpath = -1, toolbar = -1;
        if (!App::stepPenFinishHistory(d, history, records, activeTarget, false, subpath, toolbar) ||
            activeTarget != target || subpath != 0 || toolbar != 27 || history.canUndo() ||
            (records.back().layer >= 0 && d.active != targetLayer)) {
            std::fprintf(stderr, "pen resume undo failed for %s: target=%s subpath=%d toolbar=%d undo=%d\n",
                         target.c_str(), activeTarget.c_str(), subpath, toolbar, history.canUndo());
            return false;
        }
        if (!App::stepPenFinishHistory(d, history, records, activeTarget, true, subpath, toolbar) ||
            subpath != -1 || history.canRedo()) {
            std::fprintf(stderr, "pen resume redo failed for %s: target=%s subpath=%d redo=%d\n",
                         target.c_str(), activeTarget.c_str(), subpath, history.canRedo());
            return false;
        }
        activeTarget = "other path";
        return !App::stepPenFinishHistory(d, history, records, activeTarget, false, subpath, toolbar);
    };
    Doc saved = newDoc(40, 40, false);
    Subpath open; open.knots = rectangularPath(5, 5, 20, 20)[0].knots;
    saved.paths.push_back({"Saved", {open}});
    if (!verify(saved, "Saved")) return false;
    Doc vectorMask = newDoc(40, 40, false);
    vectorMask.cur().hasVectorMask = true;
    vectorMask.cur().vectorMaskPath = {open};
    vectorMask.layers.push_back(emptyLayer(vectorMask, "Other"));
    if (!verify(vectorMask, App::PATH_VECTOR_MASK_TARGET)) return false;
    Doc shape = newDoc(40, 40, false);
    Layer layer = emptyLayer(shape, "Shape");
    layer.shape.kind = SHAPE_PATH; layer.shape.path = {open};
    shape.layers.push_back(std::move(layer)); shape.active = 1;
    if (!verify(shape, App::PATH_SHAPE_LAYER_TARGET)) return false;

    Doc closed = newDoc(40, 40, false);
    closed.workPath = {open};
    History history;
    history.push(closed, "Close Path");
    closed.workPath[0].closed = true;
    std::vector<App::PenFinishRecord> records;
    std::string activeTarget;
    if (!App::recordPenFinish(closed, history, records, "work", 0, 27, "Close Path", false)) return false;
    int subpath = -1, toolbar = -1;
    const bool undoClose = App::stepPenFinishHistory(closed, history, records, activeTarget, false, subpath, toolbar);
    const bool validUndoClose = undoClose && activeTarget == "work" && subpath == 0 && !closed.workPath[0].closed;
    const bool redoClose = validUndoClose && App::stepPenFinishHistory(closed, history, records, activeTarget, true, subpath, toolbar);
    if (!redoClose || subpath != -1 || !closed.workPath[0].closed)
        std::fprintf(stderr, "pen close history failed: undo=%d target=%s subpath=%d closed=%d redo=%d\n",
                     undoClose, activeTarget.c_str(), subpath, closed.workPath[0].closed, redoClose);
    return redoClose && subpath == -1 && closed.workPath[0].closed;
}

// after PhotoCraft (crates/ui-egui/src/tools/direct_select.rs marquee and anchor drag)
static bool directSelectionMarqueePicksAndMovesAnchors() {
    BezierPath path = rectangularPath(2, 2, 20, 20);
    const auto picked = App::pathAnchorsInRect(path, 3, 3, 1, 1);
    if (picked != std::vector<std::array<int, 2>>{{0, 0}}) return false;
    const auto all = App::pathAnchorsInRect(path, 20, 20, 2, 2);
    if (all.size() != 4) return false;
    const BezierPath before = path;
    if (!App::movePathAnchors(path, {{0, 0}, {0, 1}}, 3, -4) ||
        path[0].knots[0].ax != 5 || path[0].knots[0].iy != -2 ||
        path[0].knots[1].ax != 23 || path[0].knots[1].ay != -2 ||
        path[0].knots[2].ax != before[0].knots[2].ax) return false;
    const BezierPath moved = path;
    return !App::movePathAnchors(path, {{0, 0}, {1, 0}}, 1, 1) && path[0].knots[0].ax == moved[0].knots[0].ax &&
           App::pathAnchorsInRect(path, NAN, 0, 1, 1).empty();
}

static bool customShapePresetLibraryPersistsNamedPaths() {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "chimera-custom-shapes-selftest.chimera";
    const std::vector<App::CustomShapePreset> source = {
        {"Rain \"Ring\"", rectangularPath(10.125f, 20.25f, 20.5f, 40.75f)},
        {"Second shape", rectangularPath(2, 4, 8, 16)}
    };
    std::vector<App::CustomShapePreset> loaded;
    std::string error;
    bool okay = App::saveCustomShapeLibrary(file, source, error) && App::loadCustomShapeLibrary(file, loaded, error);
    std::error_code ec;
    std::filesystem::remove(file, ec);
    if (!okay || loaded.size() != source.size() || loaded[0].name != source[0].name ||
        loaded[1].name != source[1].name || loaded[0].path.size() != 1 ||
        loaded[0].path[0].knots.size() != 4 || !loaded[0].path[0].closed) return false;
    return std::fabs(loaded[0].path[0].knots[2].ax - 20.5f) < 1e-4f &&
           std::fabs(loaded[0].path[0].knots[2].ay - 40.75f) < 1e-4f;
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/paths.rs path_to_selection)
static bool pathSelectionDialogRenderingAndOperations() {
    const BezierPath path = rectangularPath(4, 4, 12, 12);
    Doc d = newDoc(16, 16, false);
    if (!App::pathSelectionCombine(d, path, 0, false, 0)) return false;
    const std::vector<uint8_t> fresh = d.sel;
    if (fresh.empty() || std::any_of(fresh.begin(), fresh.end(), [](uint8_t v) { return v != 0 && v != 255; })) return false;
    Doc antiAliased = newDoc(16, 16, false);
    if (!App::pathSelectionCombine(antiAliased, rectangularPath(4.25f, 4.25f, 12.25f, 12.25f), 0, true, 0) ||
        std::none_of(antiAliased.sel.begin(), antiAliased.sel.end(), [](uint8_t v) { return v > 0 && v < 255; })) return false;
    d.sel.assign((size_t)d.w * d.h, 0);
    for (int y = 0; y < d.h; ++y) for (int x = 0; x < 8; ++x) d.sel[(size_t)y * d.w + x] = 255;
    auto area = [](const std::vector<uint8_t>& selection) {
        return std::accumulate(selection.begin(), selection.end(), 0);
    };
    const int baseArea = area(d.sel);
    if (!App::pathSelectionCombine(d, path, 0, true, 1) || area(d.sel) <= baseArea) return false;
    d.sel.assign((size_t)d.w * d.h, 0);
    for (int y = 0; y < d.h; ++y) for (int x = 0; x < 8; ++x) d.sel[(size_t)y * d.w + x] = 255;
    if (!App::pathSelectionCombine(d, path, 0, true, 2) || area(d.sel) >= baseArea) return false;
    d.sel.assign((size_t)d.w * d.h, 0);
    for (int y = 0; y < d.h; ++y) for (int x = 0; x < 8; ++x) d.sel[(size_t)y * d.w + x] = 255;
    if (!App::pathSelectionCombine(d, path, 0, true, 3) || area(d.sel) >= area(fresh)) return false;
    if (!App::pathSelectionCombine(d, path, 2, true, 0) ||
        std::none_of(d.sel.begin(), d.sel.end(), [](uint8_t v) { return v > 0 && v < 255; })) return false;
    return !App::pathSelectionCombine(d, path, -1, true, 0);
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/paths.rs path_fill)
static bool pathFillHonoursDialogContentsAndSelection() {
    Doc d = newDoc(20, 20, false);
    d.sel.assign((size_t)d.w * d.h, 0);
    for (int y = 0; y < d.h; ++y) for (int x = 0; x < 10; ++x) d.sel[(size_t)y * d.w + x] = 255;
    const uint8_t red[4] = {255, 0, 0, 255};
    if (!App::pathFillApply(d, rectangularPath(2, 2, 18, 18), red, 0.5f, BM_Normal, 0, true)) return false;
    const uint8_t* inside = d.cur().img.at(5, 10);
    const uint8_t* outsideSelection = d.cur().img.at(15, 10);
    if (inside[0] != 255 || inside[1] != 0 || inside[3] < 127 || inside[3] > 128 ||
        outsideSelection[3] != 0 || d.cur().img.at(0, 0)[3] != 0) return false;
    return !App::pathFillApply(d, rectangularPath(2, 2, 18, 18), red, 1, BM_Normal, 251, true);
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/paths.rs stroke_path_simulate_pressure_tapers_both_ends)
static bool pathStrokeDialogPressureTapersBothEnds() {
    Knot a; a.ax = a.ix = a.ox = 3; a.ay = a.iy = a.oy = 8;
    Knot b; b.ax = b.ix = b.ox = 20; b.ay = b.iy = b.oy = 8;
    const BezierPath path = {Subpath{{a, b}, false, PATH_COMBINE}};
    const uint8_t white[3] = {255, 255, 255};
    Doc steady = newDoc(24, 16, false), tapered = newDoc(24, 16, false);
    if (!App::pathStrokeApply(steady, path, 0, 6, 1, 1, white, 0.5f, false) ||
        !App::pathStrokeApply(tapered, path, 0, 6, 1, 1, white, 0.5f, true)) return false;
    auto alpha = [](const Doc& doc, int x0, int x1) {
        int sum = 0;
        const Layer& layer = doc.layers[0];
        for (int y = 0; y < doc.h; ++y) for (int x = x0; x < x1; ++x) sum += layer.img.at(x, y)[3];
        return sum;
    };
    return App::pathStrokePressureAt(0) == 0 && App::pathStrokePressureAt(0.5) == 1 &&
           std::fabs(App::pathStrokePressureAt(0.25) - 0.7071067f) < 1e-5f &&
           alpha(tapered, 0, 7) < alpha(steady, 0, 7) &&
           alpha(tapered, 16, 24) < alpha(steady, 16, 24) &&
           alpha(tapered, 8, 15) > 0;
}

static double traceMaxDeviation(const Subpath& path, const std::vector<VectorTrace::Point>& samples) {
    const size_t count = path.closed ? path.knots.size() : path.knots.size() - 1;
    std::vector<VectorTrace::Point> curve;
    for (size_t i = 0; i < count; ++i) {
        const Knot& a = path.knots[i]; const Knot& b = path.knots[(i + 1) % path.knots.size()];
        const std::array<VectorTrace::Point, 4> segment = {{{a.ax,a.ay}, {a.ox,a.oy}, {b.ix,b.iy}, {b.ax,b.ay}}};
        for (int k = 0; k <= 400; ++k) {
            const double t = k / 400.0, mt = 1 - t;
            const double weights[] = {mt * mt * mt, 3 * mt * mt * t, 3 * mt * t * t, t * t * t};
            VectorTrace::Point point{0, 0};
            for (int j = 0; j < 4; ++j) { point[0] += segment[j][0] * weights[j]; point[1] += segment[j][1] * weights[j]; }
            curve.push_back(point);
        }
    }
    double maximum = 0;
    for (const auto& sample : samples) {
        double nearest = std::numeric_limits<double>::max();
        for (const auto& point : curve) nearest = std::min(nearest, std::hypot(point[0] - sample[0], point[1] - sample[1]));
        maximum = std::max(maximum, nearest);
    }
    return maximum;
}

// after PhotoCraft (crates/vector/src/trace.rs square_contour_orientation_and_count)
static bool traceContourOrientationAndCount() {
    const int width = 6, height = 5;
    std::vector<float> values(width * height, 0);
    for (int y = 1; y < 4; ++y) for (int x = 1; x < 5; ++x) values[(size_t)y * width + x] = 1;
    const auto contours = VectorTrace::contours(values, width, height, 0);
    if (contours.size() != 1) return false;
    double area = 0;
    for (size_t i = 0; i < contours[0].size(); ++i) {
        const auto& a = contours[0][i]; const auto& b = contours[0][(i + 1) % contours[0].size()];
        area += a[0] * b[1] - b[0] * a[1];
    }
    area *= 0.5;
    return area < 0 && std::fabs(-area - 11.5) < 1e-9;
}

// after PhotoCraft (crates/vector/src/trace.rs traced_rect_has_corners)
static bool tracedRectangleHasCorners() {
    const int width = 40, height = 30;
    std::vector<float> values(width * height, 0);
    for (int y = 5; y < 25; ++y) for (int x = 5; x < 35; ++x) values[(size_t)y * width + x] = 1;
    const BezierPath path = VectorTrace::traceMask(values, width, height, 0, 1);
    if (path.size() != 1) return false;
    const auto& knots = path[0].knots;
    return knots.size() >= 4 && knots.size() <= 12 &&
           std::count_if(knots.begin(), knots.end(), [](const Knot& knot) { return !knot.smooth; }) >= 4;
}

// after PhotoCraft (crates/vector/src/trace.rs fit_trace_follows_fixtures_with_few_anchors)
static bool freehandTraceFitsFixtures() {
    const double tolerance = 2;
    std::vector<VectorTrace::Point> line;
    for (int i = 0; i <= 100; ++i) line.push_back({10.0 + 3 * i, 50.0 + (i % 2 == 0 ? 0.5 : -0.5)});
    Subpath path;
    if (!VectorTrace::fitTrace(line, tolerance, false, path) || path.closed || path.knots.size() != 2 ||
        traceMaxDeviation(path, line) > tolerance + 0.05) return false;

    const std::array<VectorTrace::Point, 6> turns = {{{0,0}, {60,0}, {60,60}, {120,60}, {120,120}, {180,120}}};
    std::vector<VectorTrace::Point> zig;
    for (size_t i = 0; i + 1 < turns.size(); ++i)
        for (int k = 0; k < 30; ++k) zig.push_back({turns[i][0] + (turns[i + 1][0] - turns[i][0]) * k / 30.0,
                                                   turns[i][1] + (turns[i + 1][1] - turns[i][1]) * k / 30.0});
    zig.push_back(turns.back());
    if (!VectorTrace::fitTrace(zig, tolerance, false, path) || path.knots.size() != turns.size()) return false;
    for (size_t i = 0; i < turns.size(); ++i)
        if (std::fabs(path.knots[i].ax - turns[i][0]) > 1e-3f || std::fabs(path.knots[i].ay - turns[i][1]) > 1e-3f) return false;
    if (std::any_of(path.knots.begin() + 1, path.knots.end() - 1, [](const Knot& knot) { return knot.smooth; }) ||
        traceMaxDeviation(path, zig) > tolerance + 0.05) return false;

    std::vector<VectorTrace::Point> circle;
    for (int i = 0; i < 180; ++i) {
        const double angle = i * 2.0 * 3.14159265358979323846 / 180.0;
        circle.push_back({100 + 80 * std::cos(angle), 100 + 80 * std::sin(angle)});
    }
    if (!VectorTrace::fitTrace(circle, tolerance, true, path) || !path.closed ||
        path.knots.size() < 2 || path.knots.size() > 8 ||
        std::any_of(path.knots.begin(), path.knots.end(), [](const Knot& knot) { return !knot.smooth; }) ||
        traceMaxDeviation(path, circle) > tolerance + 0.05) return false;

    std::vector<VectorTrace::Point> sine;
    for (int i = 0; i <= 200; ++i) {
        const double x = i * 2.0;
        sine.push_back({x, 100 + 40 * std::sin(x / 200 * 6.283185307179586) + 0.5 - (i % 2)});
    }
    return VectorTrace::fitTrace(sine, tolerance, false, path) && path.knots.size() >= 3 && path.knots.size() <= 9 &&
           std::all_of(path.knots.begin() + 1, path.knots.end() - 1, [](const Knot& knot) { return knot.smooth; }) &&
           traceMaxDeviation(path, sine) <= tolerance + 0.05;
}

// after PhotoCraft (crates/vector/src/trace.rs fit_trace_survives_hostile_input)
static bool freehandTraceRejectsHostileInput() {
    Subpath path;
    if (VectorTrace::fitTrace({}, 2, false, path) ||
        VectorTrace::fitTrace(std::vector<VectorTrace::Point>(50, {1, 1}), 2, false, path) ||
        VectorTrace::fitTrace({{std::numeric_limits<double>::quiet_NaN(), 0}, {INFINITY, 1}, {1e300, 2}},
                              std::numeric_limits<double>::quiet_NaN(), true, path)) return false;
    std::vector<VectorTrace::Point> longTrace;
    longTrace.reserve(200000);
    for (int i = 0; i < 200000; ++i) longTrace.push_back({i * 0.01, std::sin(i * 0.001) * 40});
    return VectorTrace::fitTrace(longTrace, -5, false, path) && path.knots.size() >= 2 &&
           std::all_of(path.knots.begin(), path.knots.end(), [](const Knot& knot) {
               return std::isfinite(knot.ax) && std::isfinite(knot.oy);
           });
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs freeform_finish_owned)
static bool freeformPenFitsCurvesAndUsesPhotoShopCloseTolerance() {
    std::vector<VectorTrace::Point> loop;
    for (int i = 0; i < 80; ++i) {
        const double angle = i * 2.0 * 3.14159265358979323846 / 80.0;
        loop.push_back({100 + 40 * std::cos(angle), 100 + 40 * std::sin(angle)});
    }
    loop.push_back({142.9, 102.9});
    Subpath path;
    if (!App::fitFreeformPenPath(loop, 1, 2, path) || !path.closed) return false;
    loop.back()[0] = 143.01;
    if (!App::fitFreeformPenPath(loop, 1, 2, path) || path.closed) return false;
    const std::vector<VectorTrace::Point> shortLoop = {{0, 0}, {5, 0}, {5, 5}, {0, 5}, {2, 2}};
    if (!App::fitFreeformPenPath(shortLoop, 1, 2, path) || path.closed) return false;
    const std::vector<VectorTrace::Point> line = {{0, 0}, {60, 0}};
    if (!App::fitFreeformPenPath(line, 1, 2, path) || path.closed || path.knots.size() != 2 ||
        App::fitFreeformPenPath({{10, 10}, {10, 10}}, 1, 2, path)) return false;
    std::vector<VectorTrace::Point> sine;
    for (int i = 0; i <= 160; ++i) sine.push_back({i * 2.0, 80 + 30 * std::sin(i / 160.0 * 6.283185307179586)});
    Subpath tight, loose;
    return App::fitFreeformPenPath(sine, 1, 0.5, tight) && App::fitFreeformPenPath(sine, 1, 8, loose) &&
           traceMaxDeviation(tight, sine) <= 0.55 && traceMaxDeviation(loose, sine) <= 8.05 &&
           traceMaxDeviation(tight, sine) < traceMaxDeviation(loose, sine);
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen_rubber_band_tests.rs off_by_default_the_pen_draws_no_line_to_the_pointer)
static bool penRubberBandPreviewDefaultsOffAndLeavesOtherPensOn() {
    return !App::penPreviewLineVisible(true, false) && App::penPreviewLineVisible(true, true) &&
           App::penPreviewLineVisible(false, false) && App::penPreviewLineVisible(false, true);
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs pen_break_handle)
static bool penAltBreaksTheOutHandleWithoutMovingTheIncomingCurve() {
    Knot broken; broken.ax = broken.ay = 10; broken.ix = 8; broken.iy = 10;
    bool wasBroken = App::dragPenOutHandle(broken, 20, 10, true, true, false, false);
    if (!wasBroken || broken.ox != 20 || broken.oy != 10 || broken.ix != 8 || broken.iy != 10 || broken.smooth) return false;
    wasBroken = App::dragPenOutHandle(broken, 25, 12, true, false, wasBroken, false);
    if (!wasBroken || broken.ox != 25 || broken.oy != 12 || broken.ix != 8 || broken.iy != 10) return false;
    Knot linked; linked.ax = linked.ay = 10; linked.ix = 8; linked.iy = 10; linked.smooth = true;
    if (App::dragPenOutHandle(linked, 20, 15, true, false, false, false) ||
        linked.ox != 20 || linked.oy != 15 || linked.ix != 0 || linked.iy != 5 || !linked.smooth) return false;
    return !App::dragPenOutHandle(linked, 15, 20, false, true, false, false) &&
           linked.ix == 5 && linked.iy == 0 && linked.smooth;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs pen_grab_handle)
static bool penAltGrabsTheLastAnchorHandlesIndependently() {
    Knot knot; knot.ax = 100; knot.ay = 20; knot.ix = 80; knot.iy = 0;
    knot.ox = 120; knot.oy = 40; knot.smooth = true;
    bool incoming = false;
    if (!App::penHandleAt(knot, 80, 0, 1, incoming) || !incoming ||
        !App::penHandleAt(knot, 120, 40, 1, incoming) || incoming) return false;
    if (App::penHandleAt(knot, 114, 40, 1, incoming) || App::penHandleAt(knot, 100, 20, 1, incoming))
        return false;
    knot.ox = knot.ax; knot.oy = knot.ay;
    return !App::penHandleAt(knot, 80, 0, 1, incoming);
}

// after PhotoCraft (crates/ui-egui/src/tools/anchor_tools.rs pen_auto)
static bool penAutoAddDeleteEditsSegmentsAndInteriorAnchors() {
    BezierPath path = rectangularPath(10, 10, 30, 30);
    int sub = -1, knot = -1;
    if (App::autoAddDeletePathAnchor(path, 20, 10, 1, true, false, sub, knot) != App::AUTO_ANCHOR_ADDED ||
        sub != 0 || knot != 1 || path[0].knots.size() != 5 || !path[0].knots[1].smooth ||
        path[0].knots[1].ax != 20 || path[0].knots[1].ay != 10) return false;
    if (App::autoAddDeletePathAnchor(path, 20, 10, 1, true, false, sub, knot) != App::AUTO_ANCHOR_DELETED ||
        sub != 0 || knot != 1 || path[0].knots.size() != 4) return false;
    const BezierPath unchanged = path;
    if (App::autoAddDeletePathAnchor(path, 20, 10, 1, false, false, sub, knot) != App::AUTO_ANCHOR_NONE ||
        path[0].knots.size() != unchanged[0].knots.size() ||
        App::autoAddDeletePathAnchor(path, 20, 10, 1, true, true, sub, knot) != App::AUTO_ANCHOR_NONE ||
        path[0].knots.size() != unchanged[0].knots.size()) return false;
    BezierPath open = rectangularPath(10, 10, 30, 30);
    open[0].closed = false;
    return App::autoAddDeletePathAnchor(open, 10, 10, 1, true, false, sub, knot) == App::AUTO_ANCHOR_NONE &&
           open[0].knots.size() == 4;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs resume_at, resumed)
static bool penResumesOpenPathsFromEitherEndpoint() {
    BezierPath path = rectangularPath(10, 10, 30, 30);
    path[0].closed = false;
    Subpath second = path[0];
    for (Knot& knot : second.knots) {
        knot.ax += 100; knot.ix += 100; knot.ox += 100;
    }
    path.push_back(second);
    int sub = -1;
    bool reverse = false;
    if (!App::findOpenPathEndpoint(path, 111, 10, 1, sub, reverse) || sub != 1 || !reverse) return false;
    if (!App::findOpenPathEndpoint(path, 10, 30, 1, sub, reverse) || sub != 0 || reverse) return false;
    if (App::findOpenPathEndpoint(path, 1000, 1000, 1, sub, reverse)) return false;
    const Subpath original = path[1];
    App::reversePathSubpath(path[1]);
    if (path[1].knots.size() != original.knots.size()) return false;
    for (size_t i = 0; i < original.knots.size(); ++i) {
        const Knot& before = original.knots[original.knots.size() - 1 - i];
        const Knot& after = path[1].knots[i];
        if (after.ax != before.ax || after.ay != before.ay ||
            after.ix != before.ox || after.iy != before.oy ||
            after.ox != before.ix || after.oy != before.iy) return false;
    }
    path[0].closed = true;
    return !App::findOpenPathEndpoint(path, 10, 10, 1, sub, reverse) &&
           App::findOpenPathEndpoint(path, 110, 30, 1, sub, reverse) && sub == 1 && reverse;
}

// after PhotoCraft (crates/vector/src/edit.rs curvature_knots)
static bool curvaturePenUsesChordalHandlesAndReflowsTheLoop() {
    Subpath path;
    path.closed = true;
    for (const std::array<float, 2> point : {std::array<float, 2>{0, 50}, {100, 0}, {200, 50}, {100, 100}}) {
        Knot knot; knot.ax = knot.ix = knot.ox = point[0]; knot.ay = knot.iy = point[1]; knot.smooth = true;
        path.knots.push_back(knot);
    }
    App::refreshCurvaturePath(path);
    const float thirdDiagonal = std::sqrt(12500.0f) / 3.0f;
    if (std::fabs(path.knots[1].ix - (100 - thirdDiagonal)) > 0.001f ||
        std::fabs(path.knots[1].ox - (100 + thirdDiagonal)) > 0.001f ||
        path.knots[1].iy != 0 || path.knots[1].oy != 0) return false;
    const float oldNeighborHandle = path.knots[0].oy;
    path.knots[1].ay += 60;
    App::refreshCurvaturePath(path);
    return std::fabs(path.knots[1].iy - (60 - thirdDiagonal)) > 0.01f &&
           std::fabs(path.knots[0].oy - oldNeighborHandle) > 0.01f;
}

// after PhotoCraft (crates/vector/src/edit.rs curvature_knots)
static bool curvaturePenHonorsCornersAndOpenEndpoints() {
    Subpath closed = rectangularPath(0, 0, 100, 100)[0];
    closed.knots[0].ix = -3; closed.knots[0].ox = 4;
    closed.knots[1].smooth = true;
    App::refreshCurvaturePath(closed);
    const float diagonalThird = 100.0f / (3.0f * std::sqrt(2.0f));
    if (std::fabs(closed.knots[1].ix - (100.0f - diagonalThird)) > 0.001f ||
        std::fabs(closed.knots[1].iy + diagonalThird) > 0.001f ||
        std::fabs(closed.knots[1].ox - (100.0f + diagonalThird)) > 0.001f ||
        std::fabs(closed.knots[1].oy - diagonalThird) > 0.001f ||
        closed.knots[0].ix != -3 || closed.knots[0].ox != 4) return false;
    Subpath open;
    for (const std::array<float, 2> point : {std::array<float, 2>{0, 50}, {50, 0}, {100, 50}}) {
        Knot knot; knot.ax = knot.ix = knot.ox = point[0]; knot.ay = knot.iy = knot.oy = point[1]; knot.smooth = true;
        open.knots.push_back(knot);
    }
    App::refreshCurvaturePath(open);
    return std::fabs(open.knots[1].ix - (50.0f - std::sqrt(5000.0f) / 3.0f)) < 0.001f &&
           std::fabs(open.knots[1].ox - (50.0f + std::sqrt(5000.0f) / 3.0f)) < 0.001f &&
           open.knots[0].ox != open.knots[0].ax && open.knots[2].ix != open.knots[2].ax;
}

// after PhotoCraft (crates/vector/src/edit.rs curvature_knots)
static bool curvaturePenCoincidentAnchorsKeepFiniteHandles() {
    Subpath path;
    for (int i = 0; i < 3; ++i) {
        Knot knot; knot.ax = knot.ix = knot.ox = 5; knot.ay = knot.iy = knot.oy = 7; knot.smooth = true;
        path.knots.push_back(knot);
    }
    App::refreshCurvaturePath(path);
    return std::all_of(path.knots.begin(), path.knots.end(), [](const Knot& knot) {
        return std::isfinite(knot.ix) && std::isfinite(knot.iy) && std::isfinite(knot.ox) && std::isfinite(knot.oy) &&
               knot.ix == knot.ax && knot.iy == knot.ay && knot.ox == knot.ax && knot.oy == knot.ay;
    });
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/curvature.rs curvature_toggle)
static bool curvaturePenDoubleClickTogglesCornerAndSmoothPoints() {
    BezierPath path = rectangularPath(0, 0, 100, 100);
    int sub = -1, knot = -1;
    if (!App::hitCurvatureAnchor(path, 101, 0, 1, sub, knot) || sub != 0 || knot != 1 ||
        !App::toggleCurvaturePathPoint(path[sub], knot) || !path[0].knots[1].smooth) return false;
    const float handleLength = 100.0f / (3.0f * std::sqrt(2.0f));
    if (std::fabs(path[0].knots[1].ix - (100.0f - handleLength)) > 0.001f ||
        std::fabs(path[0].knots[1].iy + handleLength) > 0.001f ||
        !App::toggleCurvaturePathPoint(path[0], 1) || path[0].knots[1].smooth ||
        path[0].knots[1].ix != path[0].knots[1].ax || path[0].knots[1].ox != path[0].knots[1].ax ||
        App::toggleCurvaturePathPoint(path[0], 8)) return false;
    BezierPath nearby;
    for (float x : {0.0f, 5.0f}) {
        Subpath one;
        Knot anchor; anchor.ax = anchor.ix = anchor.ox = x; one.knots.push_back(anchor);
        nearby.push_back(one);
    }
    return App::hitCurvatureAnchor(nearby, 4, 0, 1, sub, knot) && sub == 1 && knot == 0 &&
           !App::hitCurvatureAnchor(nearby, 12, 0, 1, sub, knot);
}

// after PhotoCraft (crates/vector/src/trace.rs corners_have_bounded_work_for_many_tiny_segments)
static bool pathCornerDetectionWorkIsBounded() {
    std::vector<VectorTrace::Point> points;
    points.reserve(20000);
    for (int i = 0; i < 20000; ++i) points.push_back({i * 0.01, i % 2 == 0 ? 0.0 : 1e-5});
    return VectorTrace::cornerIndices(points, 100, false).size() <= points.size();
}

// after PhotoCraft (crates/vector/src/trace.rs contours_reject_empty_rect_and_clean_non_finite_values)
static bool pathContoursRejectInvalidMasks() {
    if (!VectorTrace::contours({}, 0, 1000000000, 0).empty() ||
        !VectorTrace::contours({}, 1000000000, 0, 0).empty() ||
        !VectorTrace::contours({1}, 10, 10, 0).empty()) return false;
    const int width = 6, height = 6;
    std::vector<float> values(width * height, 0);
    for (int y = 1; y < 5; ++y) for (int x = 1; x < 5; ++x) values[(size_t)y * width + x] = INFINITY;
    values[2 * width + 2] = std::numeric_limits<float>::quiet_NaN();
    values[width + 1] = values[width + 2] = values[2 * width + 1] = 1;
    const BezierPath path = VectorTrace::traceMask(values, width, height, std::numeric_limits<float>::quiet_NaN(), 1);
    return !path.empty() && std::all_of(path.begin(), path.end(), [](const Subpath& subpath) {
        return std::all_of(subpath.knots.begin(), subpath.knots.end(), [](const Knot& knot) {
            return std::isfinite(knot.ax) && std::isfinite(knot.ay) && std::isfinite(knot.ix) &&
                   std::isfinite(knot.iy) && std::isfinite(knot.ox) && std::isfinite(knot.oy);
        });
    });
}

// A deep knockout replaces the previous stack composite with the Background before drawing its pixels.
static bool deepKnockoutUsesBackgroundFloor() {
    Doc d = newDoc(2, 1, true);
    d.layers.push_back(solidLayer(d, "green", 0, 255, 0));
    Layer knock = solidLayer(d, "blue", 0, 0, 255); knock.img.at(1, 0)[3] = 0; knock.knockout = KNOCKOUT_DEEP;
    d.layers.push_back(std::move(knock));
    Image out; composite(d, out, {0, 0, d.w, d.h}, false);
    return out.at(0, 0)[2] == 255 && out.at(0, 0)[1] == 0 && out.at(1, 0)[1] == 255;
}

// A pass-through group below full opacity isolates its adjustments, matching Photoshop's fill rule.
static bool partialPassThroughGroupIsIsolated() {
    auto render = [](float opacity) {
        Doc d = newDoc(1, 1, true);
        Layer inverse = emptyLayer(d, "Invert"); inverse.adj = Adjustment::make(ADJ_INVERT);
        d.layers.push_back(std::move(inverse));
        if (!groupLayers(d, {1})) return Image();
        d.groups.back().opacity = opacity;
        Image out; composite(d, out, {0, 0, 1, 1}, false); return out;
    };
    const Image full = render(1.0f), partial = render(0.4f);
    return full.w == 1 && partial.w == 1 && full.at(0, 0)[0] < 5 && partial.at(0, 0)[0] > 250;
}

// Group knockout follows the alpha of the finished group, including empty pixels outside its children.
static bool groupKnockoutUsesItsCompositeShape() {
    Doc d = newDoc(2, 1, true);
    d.layers.push_back(solidLayer(d, "green", 0, 255, 0));
    d.layers.push_back(solidLayer(d, "blue", 0, 0, 255)); d.layers.back().img.at(1, 0)[3] = 0;
    if (!groupLayers(d, {2})) return false;
    LayerGroup& group = d.groups.back(); group.passThrough = false; group.knockout = KNOCKOUT_DEEP;
    Image out; composite(d, out, {0, 0, 2, 1}, false);
    return out.at(0, 0)[2] == 255 && out.at(0, 0)[1] == 0 && out.at(1, 0)[1] == 255;
}

// PhotoCraft paragraph frames reflow the same words when their width changes.
static bool paragraphTextWrapsAndPersists() {
    Text point; point.str = "A paragraph box wraps words onto later lines"; point.size = 32;
    point.font = defaultFont();
    std::vector<float> pointPixels; float pointBox[4];
    if (!textCoverage(point, 500, 300, pointPixels, pointBox)) return false;
    Text scaled = point; scaled.scaleX = 1.5f; scaled.scaleY = 1.25f;
    std::vector<float> scaledPixels; float scaledBox[4];
    if (!textCoverage(scaled, 500, 300, scaledPixels, scaledBox)) return false;
    Text paragraph = point; paragraph.boxWidth = 90; paragraph.boxHeight = 100; paragraph.x = 160; paragraph.y = 100; paragraph.rotation = 90; paragraph.scaleX = 1.25f; paragraph.scaleY = 0.8f;
    std::vector<float> paragraphPixels; float paragraphBox[4];
    if (!textCoverage(paragraph, 500, 300, paragraphPixels, paragraphBox)) return false;
    Text roundTrip;
    if (!roundTrip.load(paragraph.save())) return false;
    Text legacy;
    if (!legacy.load("text1 41 - 48 10 20 0 0 0 1.2")) return false;
    Doc project = newDoc(500, 300, false); Fill fill; fill.kind = FILL_SOLID;
    addTextLayer(project, paragraph, fill);
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "chimera-paragraph-text-selftest.chimera";
    std::string error; Doc loaded;
    const bool projectOk = saveProject(project, path.u8string(), error) && openDoc(path.u8string(), loaded, error);
    std::error_code ec; std::filesystem::remove(path, ec);
    const auto savedText = std::find_if(loaded.layers.begin(), loaded.layers.end(), [](const Layer& l) { return l.isText(); });
    return paragraphBox[3] - paragraphBox[1] > pointBox[3] - pointBox[1] + 10 &&
           scaledBox[2] - scaledBox[0] > (pointBox[2] - pointBox[0]) * 1.2f && scaledBox[3] - scaledBox[1] > (pointBox[3] - pointBox[1]) * 1.1f &&
           std::fabs(roundTrip.boxWidth - paragraph.boxWidth) < 0.01f && roundTrip.boxHeight == paragraph.boxHeight && roundTrip.rotation == paragraph.rotation && roundTrip.scaleX == paragraph.scaleX && roundTrip.scaleY == paragraph.scaleY &&
           legacy.boxWidth == 0 && legacy.boxHeight == 0 && projectOk && savedText != loaded.layers.end() &&
           savedText->text.boxWidth == paragraph.boxWidth && savedText->text.boxHeight == paragraph.boxHeight && savedText->text.rotation == paragraph.rotation && savedText->text.scaleX == paragraph.scaleX && savedText->text.scaleY == paragraph.scaleY;
}

// PhotoCraft type-path placement keeps an editable Bezier path and places glyphs on its tangent.
static bool textFollowsBezierPathAndPersists() {
    Subpath curve;
    Knot a; a.ax = 24; a.ay = 140; a.ox = 120; a.oy = 20;
    Knot b; b.ax = 476; b.ay = 140; b.ix = 380; b.iy = 20;
    curve.knots = {a, b};
    Text text; text.str = "Text follows a curve"; text.size = 34; text.path = {curve}; text.pathText = true; text.pathStart = 12;
    std::vector<float> coverage; float box[4];
    if (!textCoverage(text, 500, 300, coverage, box)) return false;
    const float ink = std::accumulate(coverage.begin(), coverage.end(), 0.0f);
    Text closed = text; closed.path[0].closed = true;
    const auto line = flattenPath(closed.path);
    float length = 0;
    for (size_t i = 2; i < line[0].size(); i += 2) length += std::hypot(line[0][i] - line[0][i - 2], line[0][i + 1] - line[0][i - 1]);
    length += std::hypot(line[0][0] - line[0][line[0].size() - 2], line[0][1] - line[0][line[0].size() - 1]);
    closed.pathStart = length - 40;
    Text open = closed; open.path[0].closed = false;
    std::vector<float> closedCoverage, openCoverage; float cb[4], ob[4];
    if (!textCoverage(closed, 500, 300, closedCoverage, cb) || !textCoverage(open, 500, 300, openCoverage, ob)) return false;
    const float closedInk = std::accumulate(closedCoverage.begin(), closedCoverage.end(), 0.0f);
    const float openInk = std::accumulate(openCoverage.begin(), openCoverage.end(), 0.0f);
    Text bounded = text; bounded.pathEnd = 180;
    Text decoded, oldText2;
    const std::string encoded = bounded.save();
    if (!decoded.load(encoded) || !oldText2.load("text2 41 - - 34 0 0 0 0 0 1.2 0 0 1 1 0 0 1 0") || oldText2.pathEnd != -1) return false;
    Doc project = newDoc(500, 300, false); Fill fill; fill.kind = FILL_SOLID; addTextLayer(project, text, fill);
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "chimera-text-path-selftest.chimera";
    std::string error; Doc loaded;
    const bool saved = saveProject(project, path.u8string(), error) && openDoc(path.u8string(), loaded, error);
    std::error_code ec; std::filesystem::remove(path, ec);
    const auto layer = std::find_if(loaded.layers.begin(), loaded.layers.end(), [](const Layer& l) { return l.isText(); });
    const bool result=ink > 100 && box[3] < 180 && closedInk > openInk * 1.4f && decoded.pathText && decoded.path.size() == 1 && decoded.path[0].knots.size() == 2 &&
           decoded.pathEnd == bounded.pathEnd && saved && layer != loaded.layers.end() && layer->text.pathText && layer->text.path.size() == 1 && layer->text.pathStart == text.pathStart;
    return result;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs effective_range): explicit
// end markers clip open paths, while a closed path interval can pass through its start seam.
static bool textPathPlacementRangeBehaves() {
    Subpath line; Knot a; a.ax = 16; a.ay = 80; a.ox = 76; a.oy = 80; Knot b; b.ax = 184; b.ay = 80; b.ix = 124; b.iy = 80; line.knots = {a, b};
    Text text; text.str = "Path range"; text.size = 30; text.path = {line}; text.pathText = true; text.pathStart = 115; text.pathEnd = 170;
    std::vector<float> full, shortRange; float box[4], shortBox[4];
    if (!textCoverage(text, 220, 140, full, box)) return false;
    Text shortText = text; shortText.pathEnd = 130;
    if (!textCoverage(shortText, 220, 140, shortRange, shortBox)) return false;
    const float fullInk = std::accumulate(full.begin(), full.end(), 0.0f), shortInk = std::accumulate(shortRange.begin(), shortRange.end(), 0.0f);
    Subpath loop; Knot p0; p0.ax=20;p0.ay=20;p0.ox=180;p0.oy=20; Knot p1;p1.ax=180;p1.ay=20;p1.ix=20;p1.iy=20;
    Knot p2;p2.ax=180;p2.ay=180;p2.ix=180;p2.iy=20; Knot p3;p3.ax=20;p3.ay=180;p3.ix=180;p3.iy=180;
    p0.ix=20;p0.iy=180; loop.knots={p0,p1,p2,p3}; loop.closed=true;
    Text seam=text; seam.path={loop}; seam.pathStart=615; seam.pathEnd=675;
    Text beforeSeam=seam; beforeSeam.pathStart=615; beforeSeam.pathEnd=635;
    std::vector<float> seamInk, beforeInk; float seamBox[4], beforeBox[4];
    if (!textCoverage(seam,220,220,seamInk,seamBox) || !textCoverage(beforeSeam,220,220,beforeInk,beforeBox)) return false;
    const float wrapInk=std::accumulate(seamInk.begin(),seamInk.end(),0.0f), clippedInk=std::accumulate(beforeInk.begin(),beforeInk.end(),0.0f);
    return fullInk > shortInk && shortInk > 0 && wrapInk > clippedInk && clippedInk > 0;
}

// after PhotoCraft (crates/text/src/layout.rs layout_paragraph): each paragraph uses its own alignment.
static bool textParagraphAlignmentAppliesPerParagraph() {
    Text text; text.str = "wide\nsmall"; text.size = 32; text.x = 20; text.y = 20; text.boxWidth = 320;
    ParagraphStyle centered; centered.align = 1;
    ParagraphStyle right; right.align = 2;
    text.paragraphs = {{5, centered}, {5, right}};
    constexpr int width = 400, height = 140;
    std::vector<float> coverage; float box[4];
    if (!textCoverage(text, width, height, coverage, box)) return false;
    int firstMin = width, firstMax = -1, secondMin = width, secondMax = -1;
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        if (coverage[(size_t)y * width + x] <= 0) continue;
        if (y < 58) { firstMin = std::min(firstMin, x); firstMax = std::max(firstMax, x); }
        else { secondMin = std::min(secondMin, x); secondMax = std::max(secondMax, x); }
    }
    return firstMax >= firstMin && secondMax >= secondMin &&
        std::abs((firstMin + firstMax) * 0.5f - (text.x + text.boxWidth * 0.5f)) <= 2.0f &&
        std::abs(secondMax - (text.x + text.boxWidth)) <= 2;
}

// after PhotoCraft (crates/text/src/tests.rs auto_and_explicit_leading): paragraph spacing moves following lines.
static bool textParagraphSpacingMovesFollowingParagraphs() {
    Text text; text.str = "a\nb"; text.size = 10; text.x = 20; text.y = 10;
    std::vector<float> coverage; float base[4];
    if (!textCoverage(text, 120, 80, coverage, base)) return false;
    ParagraphStyle first; first.spaceAfter = 5;
    Text after = text; after.paragraphs = {{after.str.size(), first}};
    float afterBox[4];
    if (!textCoverage(after, 120, 80, coverage, afterBox)) return false;
    ParagraphStyle second; second.spaceBefore = 5;
    Text before = text; before.paragraphs = {{2, ParagraphStyle{}}, {1, second}};
    float beforeBox[4];
    if (!textCoverage(before, 120, 80, coverage, beforeBox)) return false;
    return afterBox[3] > base[3] + 4.0f && beforeBox[3] > base[3] + 4.0f;
}

// after PhotoCraft (crates/text/src/layout/shaping.rs paragraph indents): indents affect placement and wrapping.
static bool textParagraphIndentsAffectPlacementAndWrapping() {
    Text text; text.str = "Indented"; text.size = 24; text.x = 12; text.y = 18;
    std::vector<float> coverage; float plain[4];
    if (!textCoverage(text, 400, 180, coverage, plain)) return false;
    auto inkMinX = [](const std::vector<float>& pixels, int width, int height) {
        int xMin = width;
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x)
            if (pixels[(size_t)y * width + x] > 0) xMin = std::min(xMin, x);
        return xMin;
    };
    const int plainInkX = inkMinX(coverage, 400, 180);
    ParagraphStyle indent; indent.startIndent = 8; indent.firstIndent = 15;
    Text shifted = text; shifted.paragraphs = {{shifted.str.size(), indent}};
    float shiftedBox[4];
    if (!textCoverage(shifted, 400, 180, coverage, shiftedBox)) return false;
    const int shiftedInkX = inkMinX(coverage, 400, 180);

    Text line; line.str = "alpha beta gamma delta epsilon zeta"; line.size = 20; line.x = 12; line.y = 18; line.boxWidth = 280;
    float oneLine[4];
    if (!textCoverage(line, 400, 180, coverage, oneLine)) return false;
    ParagraphStyle narrow; narrow.endIndent = 90;
    line.paragraphs = {{line.str.size(), narrow}};
    float wrapped[4];
    if (!textCoverage(line, 400, 180, coverage, wrapped)) return false;
    const float shift = (float)(shiftedInkX - plainInkX);
    const float plainHeight = oneLine[3] - oneLine[1], wrappedHeight = wrapped[3] - wrapped[1];
    if (std::abs(shift - 23.0f) > 2.0f || wrappedHeight <= plainHeight + 8.0f)
        fprintf(stderr, "paragraph indents: shift %.2f (expected 23), heights %.2f -> %.2f\n", shift, plainHeight, wrappedHeight);
    return std::abs(shift - 23.0f) <= 2.0f && wrappedHeight > plainHeight + 8.0f;
}

// after PhotoCraft (crates/text/src/tests.rs alignment_point_and_box): justified wrapped lines fill their frame.
static bool textJustificationFillsWrappedLines() {
    Text text; text.str = "one two three four five six"; text.size = 24; text.x = 20; text.y = 14; text.boxWidth = 160;
    ParagraphStyle style; style.align = 3;
    text.paragraphs = {{text.str.size(), style}};
    constexpr int width = 240, height = 140;
    std::vector<float> coverage; float box[4];
    if (!textCoverage(text, width, height, coverage, box)) return false;
    int firstMinY = height, firstMaxY = -1;
    for (int y = 0; y < height; ++y) {
        bool rowHasInk = false;
        for (int x = 0; x < width; ++x) rowHasInk |= coverage[(size_t)y * width + x] > 0;
        if (rowHasInk) {
            if (firstMaxY < 0) firstMinY = y;
            else if (y - firstMaxY > 2) break;
            firstMaxY = y;
        }
    }
    int firstMaxX = -1;
    for (int y = firstMinY; y <= firstMaxY; ++y) for (int x = 0; x < width; ++x)
        if (coverage[(size_t)y * width + x] > 0) firstMaxX = std::max(firstMaxX, x);
    return firstMaxY >= firstMinY && firstMaxX >= text.x + text.boxWidth - 5;
}

// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs paragraph style range): selection and caret edit only target paragraphs.
static bool typeParagraphStyleEditsSelectionAndCaret() {
    Text text; text.str = "first\nsecond\nthird";
    ParagraphStyle first; first.align = 0;
    ParagraphStyle second; second.align = 1; second.spaceAfter = 4;
    ParagraphStyle third; third.align = 2;
    text.paragraphs = {{6, first}, {7, second}, {5, third}};
    if (!App::typeSetParagraphStyle(text, 6, 12, 0, 5)) return false;
    auto runs = text.normalizedParagraphs();
    if (runs.size() != 3 || runs[0].style.align != 0 || runs[1].style.align != 5 ||
        runs[1].style.spaceAfter != 4 || runs[2].style.align != 2) return false;
    if (!App::typeSetParagraphStyle(text, 13, 13, 1, 2000)) return false;
    runs = text.normalizedParagraphs();
    if (runs.size() != 3 || runs[0].style.firstIndent != 0 ||
        runs[1].style.firstIndent != 0 || runs[2].style.firstIndent != 1296) return false;
    Text vertical; vertical.str = "vertical"; vertical.vertical = true;
    vertical.paragraphs = {{vertical.str.size(), second}};
    if (!App::typeSetParagraphStyle(vertical, 0, 0, 0, 2)) return false;
    Text defaults;
    if (!App::typeSetParagraphStyle(defaults, 0, 0, 4, 36) ||
        !App::typeSetParagraphStyle(defaults, 0, 0, 0, 1)) return false;
    defaults.align=1;
    Text created=defaults;created.str="new text";
    const auto createdParagraphs=created.normalizedParagraphs();
    return vertical.normalizedParagraphs()[0].style.align == 2 &&
        defaults.normalizedParagraphs()[0].style.spaceBefore == 36 &&
        createdParagraphs.size()==1&&createdParagraphs[0].style.align==1&&createdParagraphs[0].style.spaceBefore==36;
}

// after PhotoCraft (crates/doc/src/lib.rs char_runs and paragraph_runs): styles cover UTF-8 bytes
// without splitting a code point, and a short run list extends with the last style.
static bool richTextRunsNormalizeAndPersist() {
    Text t; t.str = "A\xc3\xa9Z"; t.size = 42;
    TextStyle first; first.size=18; first.font="Example Font"; first.bold=true;
    TextStyle second; second.size=27; second.italic=true;
    t.runs={{1,first},{1,second}};
    ParagraphStyle para; para.align=2; para.firstIndent=7.5f; para.spaceAfter=3;
    t.paragraphs={{1,para}};
    const auto runs=t.normalizedRuns(); const auto paragraphs=t.normalizedParagraphs();
    Text decoded; const bool loaded=decoded.load(t.save());
    Text old; const bool oldLoaded=old.load("text2 41 - - 48 10 20 0 0 0 1.2 0 0 1 1 0 0 0 0 -1");
    Text over=t; over.runs={{0,first},{std::numeric_limits<size_t>::max(),second},{5,first}};
    const auto clipped=over.normalizedRuns(); const auto clippedParagraphs=over.normalizedParagraphs(); Text empty=t; empty.str.clear(); empty.runs={{0,first}};
    const bool result=loaded && oldLoaded && runs.size()==2 && runs[0].bytes==1 && runs[1].bytes==3 &&
        runs[0].style.bold && runs[1].style.italic && runs[1].style.size==27 && clipped.size()==1 && clipped[0].bytes==4 && clipped[0].style==second &&
        clippedParagraphs.size()==1 && clippedParagraphs[0].bytes==4 &&
        paragraphs.size()==1 && paragraphs[0].bytes==4 && paragraphs[0].style.align==2 &&
        empty.normalizedRuns().size()==1 && empty.normalizedRuns()[0].style==first && decoded.runs.size()==2 && decoded.runs[0].bytes==1 && decoded.runs[0].style==first && decoded.runs[1].style==second && decoded.paragraphs.size()==1 &&
        decoded.paragraphs[0].style.firstIndent==7.5f && old.runs.empty();
    return result;
}

// after PhotoCraft (crates/doc/src/lib.rs TextLayer::char_runs): a style run remains attached
// to its Unicode characters when the UTF-8 text is split into visual lines.
static bool richTextStylesMapToUnicodeCharacters() {
    Text t; t.str = "A\xc3\xa9\nZ";
    TextStyle first; first.size = 18; first.bold = true;
    TextStyle second; second.size = 27; second.italic = true;
    t.runs = {{3, first}, {2, second}};
    const auto styles = t.characterStyles();
    return styles.size() == 4 && styles[0] == first && styles[1] == first &&
        styles[2] == second && styles[3] == second;
}

// after PhotoCraft (crates/text/src/layout.rs): character-run size and tracking participate in
// glyph advances and rasterization instead of being ignored in favor of layer defaults.
static bool richTextRunMetricsAffectLayoutAndInk() {
    Text base; base.str = "AB"; base.font = defaultFont(); base.size = 32;
    Text same = base; TextStyle ordinary; ordinary.font=base.font; ordinary.size=base.size; ordinary.leading=base.leading;
    same.runs = {{1, ordinary}, {1, ordinary}};
    std::vector<float> plainCoverage, sameCoverage; float plainBox[4], sameBox[4];
    if(!textCoverage(base,180,100,plainCoverage,plainBox)||!textCoverage(same,180,100,sameCoverage,sameBox))return false;
    if(plainCoverage!=sameCoverage)return false;
    Text varied=base;TextStyle first=ordinary,second=ordinary;second.size=54;second.tracking=500;
    varied.runs={{1,first},{1,second}};
    std::vector<float> variedCoverage;float variedBox[4];
    if(!textCoverage(varied,180,100,variedCoverage,variedBox))return false;
    const float plainInk=std::accumulate(plainCoverage.begin(),plainCoverage.end(),0.0f);
    const float variedInk=std::accumulate(variedCoverage.begin(),variedCoverage.end(),0.0f);
    return variedInk>plainInk*1.15f && variedBox[2]-variedBox[0]>plainBox[2]-plainBox[0]+4 && textAdvance(varied)>textAdvance(base)+4;
}
static bool richTextRunLeadingControlsSubsequentLineBaseline() {
    Text plain;plain.str="A\nB\nC";plain.font=defaultFont();plain.size=24;plain.x=20;plain.y=10;
    std::vector<float> plainCoverage;float plainBox[4];
    if(!textCoverage(plain,160,180,plainCoverage,plainBox))return false;
    Text spaced=plain;TextStyle first;first.font=plain.font;first.size=plain.size;first.leading=plain.leading;
    TextStyle second=first;second.leading=2.8f;
    spaced.runs={{2,first},{2,second},{1,first}};
    std::vector<float> spacedCoverage;float spacedBox[4];
    if(!textCoverage(spaced,160,180,spacedCoverage,spacedBox))return false;
    return spacedBox[3]-spacedBox[1]>plainBox[3]-plainBox[1]+20;
}
static bool richTextRunTransformsMatchPhotoCraft() {
    Text base;base.str="Hi";base.font=defaultFont();base.size=30;base.x=20;base.y=80;
    std::vector<float> plain;float plainBox[4];if(!textCoverage(base,240,180,plain,plainBox))return false;
    TextStyle style;style.font=base.font;style.size=base.size;style.leading=base.leading;
    auto runText=[&](TextStyle run){Text t=base;t.runs={{t.str.size(),run}};return t;};
    Text shifted=runText(style);shifted.runs[0].style.baselineShift=10;
    std::vector<float> shiftInk;float shiftBox[4];if(!textCoverage(shifted,240,180,shiftInk,shiftBox,72))return false;
    float highDpiBox[4];if(!textCoverage(shifted,240,180,shiftInk,highDpiBox,144))return false;
    Text wide=runText(style);wide.runs[0].style.horizontalScale=2;
    std::vector<float> wideInk;float wideBox[4];if(!textCoverage(wide,240,180,wideInk,wideBox))return false;
    Text tall=runText(style);tall.runs[0].style.verticalScale=2;
    std::vector<float> tallInk;float tallBox[4];if(!textCoverage(tall,240,180,tallInk,tallBox))return false;
    Text wrap=base;wrap.str="HO HO HO";wrap.boxWidth=80;Text plainWrap=wrap;plainWrap.runs={{8,style}};
    TextStyle compressed=style;compressed.horizontalScale=1.7f;Text scaledWrap=wrap;scaledWrap.runs={{8,compressed}};
    std::vector<float> plainWrapInk,scaledWrapInk;float plainWrapBox[4],scaledWrapBox[4];
    if(!textCoverage(plainWrap,240,180,plainWrapInk,plainWrapBox)||!textCoverage(scaledWrap,240,180,scaledWrapInk,scaledWrapBox))return false;
    return std::fabs((plainBox[1]-shiftBox[1])-10)<1.1f && std::fabs((plainBox[1]-highDpiBox[1])-20)<1.1f &&
        wideBox[2]-wideBox[0]>(plainBox[2]-plainBox[0])*1.7f && tallBox[3]-tallBox[1]>(plainBox[3]-plainBox[1])*1.7f &&
        scaledWrapBox[3]-scaledWrapBox[1]>plainWrapBox[3]-plainWrapBox[1];
}
static bool richTextFauxBoldAndItalicAffectInk() {
    Text text;text.str="Hi";text.font=defaultFont();text.size=30;text.x=20;text.y=80;
    TextStyle style;style.font=text.font;style.size=text.size;style.leading=text.leading;
    auto render=[&](TextStyle run,std::vector<float>& ink,float box[4]){Text t=text;t.runs={{2,run}};return textCoverage(t,240,180,ink,box);};
    std::vector<float> plain,bold,italic;float plainBox[4],boldBox[4],italicBox[4];
    if(!render(style,plain,plainBox))return false;
    TextStyle boldStyle=style;boldStyle.bold=true;
    TextStyle italicStyle=style;italicStyle.italic=true;
    if(!render(boldStyle,bold,boldBox)||!render(italicStyle,italic,italicBox))return false;
    const float plainInk=std::accumulate(plain.begin(),plain.end(),0.0f),boldInk=std::accumulate(bold.begin(),bold.end(),0.0f);
    return boldInk>plainInk*1.1f&&italicBox[2]>plainBox[2];
}
static bool richTextUnderlineAndStrikeUseFontMetrics() {
    Text text;text.str="Hi";text.font=defaultFont();text.size=30;text.x=20;text.y=80;
    TextStyle style;style.font=text.font;style.size=text.size;style.leading=text.leading;
    auto render=[&](TextStyle run,std::vector<float>& ink,float box[4]){Text t=text;t.runs={{2,run}};return textCoverage(t,240,180,ink,box);};
    std::vector<float> plain,under,strike;float plainBox[4],underBox[4],strikeBox[4];
    if(!render(style,plain,plainBox))return false;
    TextStyle underStyle=style;underStyle.underline=true;TextStyle strikeStyle=style;strikeStyle.strikethrough=true;
    if(!render(underStyle,under,underBox)||!render(strikeStyle,strike,strikeBox))return false;
    const float plainInk=std::accumulate(plain.begin(),plain.end(),0.0f);
    return std::accumulate(under.begin(),under.end(),0.0f)>plainInk&&underBox[3]>plainBox[3]&&
        std::accumulate(strike.begin(),strike.end(),0.0f)>plainInk;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs word_boundaries).
static bool typeWordBoundariesMatchPhotoCraft() {
    const std::string text="hello big world";
    return textWordBoundary(text,0,true)==5 && textWordBoundary(text,7,false)==6 &&
        textWordBoundary(text,15,false)==10 && textWordBoundary("hello",99,true)==5 &&
        textWordBoundary("hello",0,false)==0 && textWordBoundary("",4,true)==0 &&
        textWordBoundary("ab, cd",0,true)==2 && textWordBoundary("ab, cd",2,true)==6 &&
        textWordBoundary("Größe",0,true)==5;
}
static bool typeDoubleClickWordRangesMatchPhotoCraft() {
    return textWordSelection("ab, cd",2)==std::pair<size_t,size_t>{0,2}&&
        textWordSelection("ab, cd",3)==std::pair<size_t,size_t>{3,3}&&
        textWordSelection("ab, cd",6)==std::pair<size_t,size_t>{4,6}&&
        textWordSelection("Gr\xc3\xb6\xc3\x9f" "e ok",3)==std::pair<size_t,size_t>{0,5}&&
        textWordSelection("one",99)==std::pair<size_t,size_t>{0,3};
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/keys.rs handle_move_key).
static bool typeDocumentEdgeMovementMatchesPhotoCraft() {
    ImGuiInputTextState state; state.CurLenW = 6;
    if (!App::typeMoveDocumentEdge(&state, false, 4, 1, true, true) || state.Stb.cursor != 0 || state.Stb.select_start != 1 || state.Stb.select_end != 0) return false;
    if (!App::typeMoveDocumentEdge(&state, true, 0, 0, false, false) || state.Stb.cursor != 6 || state.Stb.select_start != 6 || state.Stb.select_end != 6) return false;
    return App::typeMoveDocumentEdge(&state, false, 5, 2, true, false) && state.Stb.cursor == 0 && state.Stb.select_start == 0 && state.Stb.select_end == 0;
}
static bool typeNavigationShortcutsMatchPhotoCraft() {
    using App::typeDocumentNavigationShortcut; using App::typeWordNavigationShortcut;
    return typeWordNavigationShortcut(true,false,false,false,false) &&
        typeWordNavigationShortcut(false,true,true,false,false) &&
        typeWordNavigationShortcut(false,false,false,true,true) &&
        !typeWordNavigationShortcut(false,true,false,false,false) &&
        !typeWordNavigationShortcut(true,true,false,false,false) &&
        typeDocumentNavigationShortcut(true,false,false,false) &&
        typeDocumentNavigationShortcut(false,false,true,true) &&
        !typeDocumentNavigationShortcut(true,true,false,false);
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs vertical_type_caret_selection_and_arrows_follow_the_columns).
static bool verticalTypeArrowsFollowTextColumns() {
    ImGuiInputTextState state; const std::string text="ABCD\nxyz";
    for(char c:text)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)text.size();
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=1;
    if(!App::typeMoveVerticalCaret(&state,text,1,1,1,1,false,2,false)||state.GetCursorPos()!=6)return false;
    if(!App::typeMoveVerticalCaret(&state,text,6,6,6,6,false,-2,false)||state.GetCursorPos()!=1)return false;
    if(!App::typeMoveVerticalCaret(&state,text,1,1,1,1,false,1,false)||state.GetCursorPos()!=2)return false;
    if(!App::typeMoveVerticalCaret(&state,text,2,2,2,2,false,-1,false)||state.GetCursorPos()!=1)return false;
    state.Stb.cursor=4;state.Stb.select_start=1;state.Stb.select_end=4;
    if(!App::typeMoveVerticalCaret(&state,text,4,1,4,1,true,-1,false)||state.GetCursorPos()!=1||state.HasSelection())return false;
    state.Stb.cursor=2;state.Stb.select_start=state.Stb.select_end=2;
    if(!App::typeMoveVerticalCaret(&state,text,2,2,2,2,false,1,true)||state.GetCursorPos()!=3||state.GetSelectionStart()!=2)return false;
    state.Stb.cursor=1;state.Stb.select_start=4;state.Stb.select_end=1;
    return App::typeMoveVerticalCaret(&state,text,1,1,4,4,true,1,true)&&state.GetCursorPos()==2&&state.Stb.select_start==4;
}
// after PhotoCraft (crates/text/src/layout/navigate.rs line_edge): Home/End use visual-row
// bounds and Shift extends from the original anchor.
static bool typeEditorHomeEndFollowVisualRows() {
    ImGuiInputTextState state; const std::string text="alpha\nbeta\n";
    for(char c:text)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)text.size();
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=8;
    if(!App::typeMoveEditorLineEdge(&state,text,false,8,8,false,false)||state.GetCursorPos()!=6)return false;
    if(!App::typeMoveEditorLineEdge(&state,text,true,8,8,false,false)||state.GetCursorPos()!=10)return false;
    state.Stb.cursor=8;state.Stb.select_start=3;state.Stb.select_end=8;
    if(!App::typeMoveEditorLineEdge(&state,text,false,8,3,true,true)||state.GetCursorPos()!=6||state.Stb.select_start!=3||state.GetSelectionStart()!=3)return false;
    state.Stb.cursor=3;state.Stb.select_start=8;state.Stb.select_end=3;
    const bool moved=App::typeMoveEditorLineEdge(&state,text,false,3,8,true,true);
    const bool correct=state.GetCursorPos()==0&&state.Stb.select_start==8&&state.Stb.select_end==0;
    return moved&&correct;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs step_char_metric): a selected
// range steps each character's existing metric, while a collapsed non-empty range does nothing.
static bool typeCharacterMetricsStepPerRun() {
    Text text;text.str="A\xc3\xa9Z";text.size=20;
    TextStyle first;first.size=20;first.leading=1.2f;TextStyle second;second.size=40;second.leading=1.5f;second.tracking=30;
    text.runs={{1,first},{3,second}};
    if(!App::typeStepCharacterMetric(text,1,3,2,20,72,1))return false;
    auto styles=text.characterStyles();
    if(styles.size()!=3||!(styles[0]==first)||styles[1].tracking!=50||styles[2].tracking!=50)return false;
    if(App::typeStepCharacterMetric(text,1,1,2,20,72,1))return false;
    if(!App::typeStepCharacterMetric(text,1,3,1,-2,144,1)||!App::typeStepCharacterMetric(text,1,3,0,2,72,1))return false;
    styles=text.characterStyles();
    if(!(styles[0]==first)||std::fabs(styles[1].baselineShift+2)>0.001f||std::fabs(styles[2].leading-1.55f)>0.001f)return false;
    if(!App::typeStepCharacterMetric(text,1,3,2,20000,72,1))return false;
    styles=text.characterStyles();if(styles[1].tracking!=10000||styles[2].tracking!=10000)return false;
    Text empty;empty.size=48;
    return App::typeStepCharacterMetric(empty,0,0,0,2,72,1)&&std::fabs(empty.normalizedRuns()[0].style.leading-(1.2f+2.0f/48))<0.001f;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs): leading is stored as a
// per-character point value after accounting for font size, resolution, and text transforms.
static bool typeLeadingPanelEditsSelectedRun() {
    Text text;text.str="AÃ©Z";text.size=20;TextStyle a;a.size=20;TextStyle b;b.size=40;b.leading=1.5f;text.runs={{1,a},{3,b}};
    if(!App::typeSetCharacterMetricValue(text,1,3,0,44,144,1))return false;
    const auto styles=text.characterStyles();
    return std::fabs(styles[0].leading-1.2f)<.001f&&std::fabs(styles[1].leading-2.2f)<.001f&&std::fabs(styles[2].leading-2.2f)<.001f;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs): baseline shift is a
// selection-scoped point value with the source's +/-5000 point limits.
static bool typeBaselinePanelEditsSelectedRun() {
    Text text;text.str="abc";TextStyle a,b;b.baselineShift=7;text.runs={{1,a},{2,b}};
    if(!App::typeSetCharacterMetricValue(text,1,2,1,-9000,72,1))return false;
    const auto styles=text.characterStyles();return styles[0].baselineShift==0&&styles[1].baselineShift==-5000&&styles[2].baselineShift==7;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs): horizontal scaling uses
// percentages while the document stores a ratio on each character run.
static bool typeHorizontalScalePanelEditsSelectedRun() {
    Text text;text.str="abc";TextStyle a,b;b.horizontalScale=1.2f;text.runs={{1,a},{2,b}};
    if(!App::typeSetCharacterMetricValue(text,1,2,2,150,72,1))return false;
    const auto styles=text.characterStyles();return styles[0].horizontalScale==1&&styles[1].horizontalScale==1.5f&&styles[2].horizontalScale==1.2f;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs): vertical scaling uses
// percentages and preserves neighboring character styles.
static bool typeVerticalScalePanelEditsSelectedRun() {
    Text text;text.str="abc";TextStyle a,b;b.verticalScale=.8f;text.runs={{1,a},{2,b}};
    if(!App::typeSetCharacterMetricValue(text,1,2,3,150,72,1))return false;
    const auto styles=text.characterStyles();return styles[0].verticalScale==1&&styles[1].verticalScale==1.5f&&styles[2].verticalScale==.8f;
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_shield.rs keys and hides_outside): Classic
// Mode keeps the stored Show Cropped Area choice but behaves as if it were on; H is consumed.
static bool cropClassicModeKeepsShowAreaAndShortcutRules() {
    bool classic=false,show=false;
    const int h=(int)ImGuiKey_H,p=(int)ImGuiKey_P;
    if(App::cropOptionKeyAction(true,false,false,false,false,false,false,h,classic,show)!=1||!show)return false;
    show=false;classic=true;
    if(!App::cropShieldShowsOutside(show,classic))return false;
    if(App::cropOptionKeyAction(true,false,false,false,false,false,false,h,classic,show)!=1||show)return false;
    if(App::cropOptionKeyAction(true,false,false,false,false,false,false,p,classic,show)!=2||classic)return false;
    if(App::cropShieldShowsOutside(show,classic))return false;
    for(const auto [shift,alt,ctrl,superKey,pending,defaultFrame,dragging]:{
            std::array<bool,7>{true,false,false,false,true,false,false},
            std::array<bool,7>{false,true,false,false,true,false,false},
            std::array<bool,7>{false,false,true,false,true,false,false},
            std::array<bool,7>{false,false,false,true,true,false,false},
            std::array<bool,7>{false,false,false,false,false,false,false},
            std::array<bool,7>{false,false,false,false,true,true,false},
            std::array<bool,7>{false,false,false,false,true,false,true}})
        if(App::cropOptionKeyAction(pending,defaultFrame,dragging,shift,alt,ctrl,superKey,h,classic,show)!=0)return false;
    return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs push_press_step and step): undo and redo
// restore the crop frame snapshot while keeping the document history outside this state machine.
static bool cropFrameUndoRedoUsesItsOwnHistory() {
    using Step=std::array<float,6>;
    std::vector<Step> undo,redo;
    const Step before{40,30,100,70,0,1},moved{60,30,120,70,0,1};
    if(!App::cropHistoryRecord(undo,redo,before,moved)||undo.size()!=1||!redo.empty())return false;
    Step current=moved;
    if(!App::cropHistoryStep(undo,redo,false,current)||current!=before||!undo.empty()||redo.size()!=1)return false;
    if(App::cropHistoryStep(undo,redo,false,current)||current!=before)return false;
    if(!App::cropHistoryStep(undo,redo,true,current)||current!=moved||undo.size()!=1||!redo.empty())return false;
    const Step resized{60,30,130,70,0,1};
    if(!App::cropHistoryRecord(undo,redo,current,resized)||undo.size()!=2||!redo.empty())return false;
    return App::cropHistoryStep(undo,redo,false,current)&&current==moved;
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_size.rs front_image): Front Image uses the
// document dimensions and preserves the selected px/in or px/cm resolution unit.
static bool cropFrontImageUsesCurrentDocumentAndUnits() {
    const auto inch=App::cropFrontImageFields(400,300,72,false);
    const auto centimetre=App::cropFrontImageFields(400,300,72,true);
    const auto invalid=App::cropFrontImageFields(0,300,72,false);
    return inch==std::array<std::string,3>{"400 px","300 px","72"}&&
        centimetre==std::array<std::string,3>{"400 px","300 px","28.35"}&&
        invalid==std::array<std::string,3>{"","",""};
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_size.rs keys): I is Front Image only when
// Crop owns keyboard input, a gesture is idle, and no modifier or text editor takes the key.
static bool cropFrontImageShortcutUsesUnmodifiedCropInput() {
    if(!App::cropFrontImageKeyAllowed(true,false,false,false,false,false,false))return false;
    return !App::cropFrontImageKeyAllowed(false,false,false,false,false,false,false)&&
        !App::cropFrontImageKeyAllowed(true,true,false,false,false,false,false)&&
        !App::cropFrontImageKeyAllowed(true,false,true,false,false,false,false)&&
        !App::cropFrontImageKeyAllowed(true,false,false,true,false,false,false)&&
        !App::cropFrontImageKeyAllowed(true,false,false,false,true,false,false)&&
        !App::cropFrontImageKeyAllowed(true,false,false,false,false,true,false)&&
        !App::cropFrontImageKeyAllowed(true,false,false,false,false,false,true);
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs show_frame/apply_ratio): a committed or
// cancelled hidden frame returns to the canvas bounds when a fresh press or ratio needs it.
static bool cropHiddenFrameRestoresOnlyOnDemand() {
    bool pending=false,dismissed=true;std::array<float,4> rect={8,9,18,19};
    if(!App::cropRestoreFrameState(pending,dismissed,rect,200,100)||!pending||dismissed||rect!=std::array<float,4>{0,0,200,100})return false;
    dismissed=true;pending=false;
    if(!App::cropRestoreFrameState(pending,dismissed,rect,200,100)||!pending||dismissed||rect!=std::array<float,4>{0,0,200,100})return false;
    pending=false;dismissed=true;
    return !App::cropRestoreFrameState(pending,dismissed,rect,0,100)&&!pending&&dismissed;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs toggle_char_style): mixed
// selected characters toggle on together, a fully styled selection toggles off, and caret-only text is unchanged.
static bool typeCharacterStyleShortcutsToggleSelections() {
    Text text;text.str="A\xc3\xa9Z";TextStyle plain,bold;bold.bold=true;text.runs={{1,plain},{2,bold}};
    if(!App::typeToggleCharacterStyle(text,0,2,0))return false;
    auto styles=text.characterStyles();if(styles.size()!=3||!styles[0].bold||!styles[1].bold||!styles[2].bold)return false;
    if(!App::typeToggleCharacterStyle(text,0,2,0))return false;
    styles=text.characterStyles();if(styles[0].bold||styles[1].bold||!styles[2].bold)return false;
    if(!App::typeToggleCharacterStyle(text,0,2,4)||text.characterStyles()[0].caps!=TextCaps::All)return false;
    if(!App::typeToggleCharacterStyle(text,0,2,4)||text.characterStyles()[0].caps!=TextCaps::Normal)return false;
    if(!App::typeToggleCharacterStyle(text,0,2,5)||text.characterStyles()[0].caps!=TextCaps::Small)return false;
    if(!App::typeToggleCharacterStyle(text,0,2,5)||text.characterStyles()[0].caps!=TextCaps::Normal)return false;
    if(App::typeToggleCharacterStyle(text,1,1,2)||App::typeToggleCharacterStyle(text,0,3,6))return false;
    for(int style=0;style<4;++style)if(!App::typeToggleCharacterStyle(text,0,3,style))return false;
    const auto styled=text.characterStyles();
    if(!styled[0].bold||!styled[0].italic||!styled[0].underline||!styled[0].strikethrough)return false;
    Text empty;return App::typeToggleCharacterStyle(empty,0,0,2)&&empty.normalizedRuns()[0].style.underline;
}
// after PhotoCraft (crates/text/src/layout/shaping.rs push_cased): all caps changes drawn glyphs,
// not the editable source text, and its style persists through project serialization.
static bool richTextAllCapsRendersAndPersists() {
    Text source;source.str="Stra\xc3\x9f" "e";source.size=42;source.x=20;source.y=60;
    Text upper=source;upper.str="STRASSE";TextStyle plain;plain.size=42;upper.runs={{upper.str.size(),plain}};
    TextStyle caps=plain;caps.caps=TextCaps::All;source.runs={{source.str.size(),caps}};
    std::vector<float> sourceInk,upperInk;float sourceBox[4],upperBox[4];
    if(!textCoverage(source,240,120,sourceInk,sourceBox)||!textCoverage(upper,240,120,upperInk,upperBox))return false;
    if(sourceInk!=upperInk||textAdvance(source)!=textAdvance(upper))return false;
    Text small;small.str="a";small.size=40;small.x=20;small.y=60;TextStyle smallStyle;smallStyle.size=40;smallStyle.caps=TextCaps::Small;small.runs={{1,smallStyle}};
    Text scaledCap=small;scaledCap.str="A";TextStyle scaledStyle;scaledStyle.size=28;scaledCap.runs={{1,scaledStyle}};std::vector<float> smallInk,scaledInk;float smallBox[4],scaledBox[4];
    if(!textCoverage(small,240,120,smallInk,smallBox)||!textCoverage(scaledCap,240,120,scaledInk,scaledBox)||smallInk!=scaledInk||textAdvance(small)!=textAdvance(scaledCap))return false;
    Text decoded;if(!decoded.load(source.save()))return false;
    Text oldText4;if(!oldText4.load("text4 53747261c39f65 - - 42 20 60 0 0 0 1.2 0 0 1 1 0 0 0 0 -1 372c34322c302c312e322c302c312c312c302c302c302c302c302c302c2d3b -"))return false;
    return decoded.str==source.str&&decoded.characterStyles().size()==source.characterStyles().size()&&decoded.characterStyles()[0].caps==TextCaps::All&&
        oldText4.characterStyles()[0].caps==TextCaps::Normal;
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs changed_span and replace_text): insertion
// inherits the character before the caret, replacement keeps its first character style, and edits stay UTF-8 aligned.
static bool typeEditingPreservesCharacterAndParagraphRuns() {
    Text text;text.str="ABC";TextStyle a,b,c;a.size=12;b.size=24;c.size=36;text.runs={{1,a},{1,b},{1,c}};
    if(!App::typeApplyEditorText(text,"AXBC"))return false;
    auto styles=text.characterStyles();if(styles.size()!=4||styles[0].size!=12||styles[1].size!=12||styles[2].size!=24||styles[3].size!=36)return false;
    if(!App::typeApplyEditorText(text,"AZBC"))return false;
    styles=text.characterStyles();if(styles[1].size!=12||styles[2].size!=24)return false;
    if(!App::typeApplyEditorText(text,"AZC"))return false;
    styles=text.characterStyles();if(styles.size()!=3||styles[0].size!=12||styles[1].size!=12||styles[2].size!=36)return false;
    Text unicode;unicode.str="A\xc3\xa9" "B";TextStyle u1,u2,u3;u1.size=10;u2.size=20;u3.size=30;unicode.runs={{1,u1},{2,u2},{1,u3}};
    if(!App::typeApplyEditorText(unicode,"A\xc3\xa9\xe2\x9c\xa8" "B"))return false;
    styles=unicode.characterStyles();if(styles.size()!=4||styles[0].size!=10||styles[1].size!=20||styles[2].size!=20||styles[3].size!=30)return false;
    Text paragraphs;paragraphs.str="A\nB";ParagraphStyle left,right;left.align=0;right.align=2;paragraphs.paragraphs={{2,left},{1,right}};
    if(!App::typeApplyEditorText(paragraphs,"A\nxB"))return false;
    auto paras=paragraphs.normalizedParagraphs();if(paras.size()!=2||paras[0].style.align!=0||paras[1].style.align!=2||paras[1].bytes!=2)return false;
    Text trailing;trailing.str="A\n";trailing.paragraphs={{2,left},{0,right}};
    if(!App::typeApplyEditorText(trailing,"A\nB\n"))return false;
    paras=trailing.normalizedParagraphs();return paras.size()==3&&paras.back().bytes==0&&paras.back().style.align==2;
}
// after PhotoCraft (crates/text/src/layout/paragraphs.rs next_tab_stop): tabs use 36 point stops,
// stay in the editable source string, and wrap with their expanded whitespace width.
static bool typeTabsUsePhotoCraftStops() {
    Text tab;tab.str="a\tb";tab.size=24;tab.x=4;tab.y=48;
    std::vector<float> coverage;float box72[4],box144[4];
    if(!textCoverage(tab,400,180,coverage,box72,72)||!textCoverage(tab,400,260,coverage,box144,144))return false;
    if(box144[2]-box72[2]<30||textAdvance(tab)<40)return false;
    Text stored;if(!stored.load(tab.save())||stored.str!="a\tb")return false;
    Text wrapped;wrapped.str="a\tb\tc\td\te\tf\tg";wrapped.size=24;wrapped.boxWidth=100;wrapped.boxHeight=200;
    float wrappedBox[4];if(!textCoverage(wrapped,240,260,coverage,wrappedBox,72))return false;
    return wrappedBox[2]-wrapped.x<=100.5f;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs size_applies_at_layer_and_selection_scope):
// an active selection receives a size edit and a collapsed range formats the whole text layer.
static bool typeSizeEditsRespectSelectionScope() {
    Text text;text.str="Hello world";TextStyle small,large;small.size=30;large.size=20;
    text.runs={{6,small},{5,large}};
    if(!App::typeSetCharacterSize(text,6,11,10))return false;
    auto styles=text.characterStyles();if(styles.size()!=11||styles[0].size!=30||styles[5].size!=30||styles[6].size!=10||styles[10].size!=10)return false;
    if(!App::typeSetCharacterSize(text,0,0,40))return false;
    styles=text.characterStyles();for(const TextStyle& style:styles)if(style.size!=40)return false;
    Text unicode;unicode.str="a\xc3\xa9" "z";TextStyle a,b,c;a.size=12;b.size=24;c.size=36;unicode.runs={{1,a},{2,b},{1,c}};
    if(!App::typeSetCharacterSize(unicode,1,2,18))return false;
    styles=unicode.characterStyles();return styles.size()==3&&styles[0].size==12&&styles[1].size==18&&styles[2].size==36;
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs style_range): tracking edits target the
// selected characters and preserve the other character styles.
static bool typeTrackingEditsRespectSelectionScope() {
    Text text;text.str="Hello world";TextStyle first,second;first.tracking=-20;second.tracking=80;text.runs={{6,first},{5,second}};
    if(!App::typeSetCharacterTracking(text,6,11,150))return false;
    auto styles=text.characterStyles();if(styles.size()!=11||styles[0].tracking!=-20||styles[5].tracking!=-20||styles[6].tracking!=150||styles[10].tracking!=150)return false;
    if(!App::typeSetCharacterTracking(text,0,0,-50))return false;
    styles=text.characterStyles();for(const TextStyle& style:styles)if(style.tracking!=-50)return false;
    if(!App::typeSetCharacterTracking(text,3,3,20000))return false;
    styles=text.characterStyles();for(const TextStyle& style:styles)if(style.tracking!=10000)return false;
    return true;
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs style_range): font changes split and merge
// per-character runs without moving UTF-8 character boundaries.
static bool typeFontEditsRespectSelectionScope() {
    Text text;text.str="A\xc3\xa9" "BC";TextStyle first,second,last;first.font="Base Face";second.font="Old Face";last.font="Base Face";
    text.runs={{1,first},{2,second},{2,last}};
    if(!App::typeSetCharacterFont(text,1,3,"Selected Face"))return false;
    auto styles=text.characterStyles();if(styles.size()!=4||styles[0].font!="Base Face"||styles[1].font!="Selected Face"||styles[2].font!="Selected Face"||styles[3].font!="Base Face")return false;
    Text decoded;if(!decoded.load(text.save()))return false;styles=decoded.characterStyles();if(styles.size()!=4||styles[1].font!="Selected Face"||styles[2].font!="Selected Face")return false;
    if(!App::typeSetCharacterFont(text,0,0,"Whole Layer Face"))return false;
    styles=text.characterStyles();for(const TextStyle& style:styles)if(style.font!="Whole Layer Face")return false;
    Text empty;if(!App::typeSetCharacterFont(empty,0,0,"Empty Style Face"))return false;
    return empty.font=="Empty Style Face"&&empty.normalizedRuns().front().style.font=="Empty Style Face";
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs type.edit kernPair): manual kerning starts
// at the font's current pair spacing, persists per character, and rejects line edges.
static bool typeManualPairKerningStartsFromMetrics() {
    Text text;text.str="AV";text.size=40;TextStyle style;style.size=40;text.runs={{text.str.size(),style}};
    const float before=textAdvance(text);
    if(!textAdjustKerningPair(text,1,100))return false;
    auto styles=text.characterStyles();if(styles.size()!=2||!styles[0].kerningOff||styles[0].kern<=0||styles[1].kerningOff)return false;
    const float after=textAdvance(text);if(after-before<3.5f||after-before>4.5f)return false;
    Text decoded;if(!decoded.load(text.save()))return false;styles=decoded.characterStyles();
    if(styles.size()!=2||!styles[0].kerningOff||styles[0].kern!=text.characterStyles()[0].kern)return false;
    if(!textAdjustKerningPair(decoded,1,20000)||decoded.characterStyles()[0].kern!=10000)return false;
    Text lines;lines.str="A\nV";lines.size=40;
    return !textAdjustKerningPair(lines,0,20)&&!textAdjustKerningPair(lines,1,20)&&!textAdjustKerningPair(lines,2,20);
}
static bool typeModifiedDeletionMatchesPhotoCraft() {
    ImGuiInputTextState state; const std::string text="ab, cd";
    for(char c:text)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)text.size();
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=6;
    if(!App::typePrepareModifiedDelete(&state,text,true,false,true,false,false)||state.Stb.select_start!=6||state.Stb.select_end!=4)return false;
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=2;
    if(!App::typePrepareModifiedDelete(&state,text,false,false,true,false,false)||state.Stb.select_start!=2||state.Stb.select_end!=6)return false;
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=2;
    if(!App::typePrepareModifiedDelete(&state,text,false,true,false,false,false)||state.Stb.select_end!=3)return false;
    const std::string lines="ab\ncd";state.TextW.clear();for(char c:lines)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)lines.size();
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=4;
    return App::typePrepareModifiedDelete(&state,lines,true,true,false,false,false)&&state.Stb.select_end==3;
}
static bool typeMultiClickCountsMatchPhotoCraft() {
    using App::typeNextClickCount;
    return typeNextClickCount(0,0)==1&&typeNextClickCount(0,1)==1&&typeNextClickCount(0,2)==2&&
        typeNextClickCount(0,3)==3&&typeNextClickCount(3,3)==4&&typeNextClickCount(4,3)==5&&
        typeNextClickCount(5,3)==1&&typeNextClickCount(4,1)==1;
}
static bool typeMultiClickRangesMatchPhotoCraft() {
    const std::string text="ab, cd\nnext";ImGuiInputTextState state;
    for(char c:text)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)text.size();
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=1;
    if(!App::typeApplyClickSelection(&state,text,2)||state.Stb.select_start!=0||state.Stb.select_end!=2)return false;
    state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=9;
    if(!App::typeApplyClickSelection(&state,text,3)||state.Stb.select_start!=7||state.Stb.select_end!=11)return false;
    if(!App::typeApplyClickSelection(&state,text,4)||state.Stb.select_start!=7||state.Stb.select_end!=11)return false;
    return App::typeApplyClickSelection(&state,text,5)&&state.Stb.select_start==0&&state.Stb.select_end==11;
}
static bool typeCaretActionsRestartBlink() {
    ImGuiInputTextState state;const std::string text="one two";
    for(char c:text)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)text.size();
    state.CursorAnim=0;state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=1;
    if(!App::typeMoveWordCaret(&state,text,1,1,false,true,false)||state.CursorAnim>=0)return false;
    state.CursorAnim=0;state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=1;
    if(!App::typeMoveDocumentEdge(&state,false,1,1,false,false)||state.CursorAnim>=0)return false;
    state.CursorAnim=0;state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=4;
    if(!App::typeApplyClickSelection(&state,text,2)||state.CursorAnim>=0)return false;
    state.CursorAnim=0;state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=4;
    return App::typePrepareModifiedDelete(&state,text,true,false,true,false,false)&&state.CursorAnim<0;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs type_click_skips_*): a hidden
// layer or any hidden group ancestor removes its text from Type and Move hit testing.
static bool typeHitVisibilityFollowsNestedGroups() {
    auto variants=[](){
        Doc d=newDoc(256,256,false); Text t; t.str="Visible text"; t.x=40; t.y=96; t.size=48;
        Fill f; f.kind=FILL_SOLID;
        for(int i=0;i<3;++i)addTextLayer(d,t,f);
        return d;
    };
    Doc d=variants();
    if(!groupLayers(d,{2,3})||d.layers.size()!=4)return false;
    d.groups.back().visible=false;
    if(!layerShown(d,1)||layerShown(d,2)||layerShown(d,3))return false;

    d=variants();
    d.layers[2].visible=false;
    if(!groupLayers(d,{3}))return false;
    const int inner=d.groups.back().id;
    LayerGroup outer;outer.id=inner+1;outer.stackIndex=3;outer.name="Outer";outer.visible=false;outer.expanded=true;
    d.groups.back().parentId=outer.id;d.groups.push_back(outer);
    if(!layerShown(d,1)||layerShown(d,3))return false;

    d=variants(); d.layers[2].visible=false; d.layers[3].visible=false;
    if(!layerShown(d,1)||layerShown(d,2)||layerShown(d,3))return false;
    d.layers[1].visible=false; d.layers[2].visible=false; d.layers[3].visible=true;
    return !layerShown(d,1)&&!layerShown(d,2)&&layerShown(d,3)&&!layerShown(d,-1);
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs a_name_from_text_after_blank_lines_keeps_following_the_text).
static bool textLayerNameSkipsLeadingBlankLines() {
    Doc d=newDoc(20,20,false); Text t; t.str="\n\nTitle"; Fill f; f.kind=FILL_SOLID;
    addTextLayer(d,t,f);
    if(d.cur().name!="Title") return false;
    t.str="\nSubtitle"; addTextLayer(d,t,f);
    return d.cur().name=="Subtitle" && textLayerName("\nSubtitle")=="Subtitle" && textLayerName("\n\n")=="Text";
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs smart_quotes_are_typographic).
static bool smartQuotesMapOpeningAndClosingContext() {
    return textSmartQuotes("\"Hello\"")=="\xe2\x80\x9cHello\xe2\x80\x9d" &&
        textSmartQuotes("don't")=="don\xe2\x80\x99t" &&
        textSmartQuotes("(\"x\")")=="(\xe2\x80\x9cx\xe2\x80\x9d)" &&
        textSmartQuotes("--'x'")=="--\xe2\x80\x98x\xe2\x80\x99" &&
        textSmartQuotes("\"\"")=="\xe2\x80\x9c\xe2\x80\x9d" &&
        textSmartQuotes("/\"x\"")=="/\xe2\x80\x9dx\xe2\x80\x9d" &&
        textSmartQuotes("\xe2\x80\x94\"x\"")=="\xe2\x80\x94\xe2\x80\x9cx\xe2\x80\x9d" &&
        textSmartQuotesTyped("a","\"b")=="\xe2\x80\x9d" "b" &&
        textSmartQuotesTyped(" ","\"you\"")=="\xe2\x80\x9cyou\xe2\x80\x9d" &&
        textSmartQuoteCharacter(0x2014,'"')==0x201c && textSmartQuoteCharacter('/','"')==0x201d;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs smart_quotes_preference_controls_typed_quotes).
static bool typedSmartQuotesUseTheExistingCaretContext() {
    const std::string prefix="keep /";
    const std::string typed="\"new\"";
    return prefix=="keep /" && textSmartQuotesTyped(prefix,typed)=="\xe2\x80\x9dnew\xe2\x80\x9d" &&
        textSmartQuotesTyped(" ","\"new\"")=="\xe2\x80\x9cnew\xe2\x80\x9d";
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs type_unit_follows_the_units_and_rulers_preference).
static bool typeUnitsFollowResolution() {
    const TextUnit pt=textUnit(0,72), px72=textUnit(1,72), px144=textUnit(1,144), mm=textUnit(2,144);
    return pt.scale==1 && std::strcmp(pt.label,"pt")==0 && px72.scale==1 && std::strcmp(px72.label,"px")==0 &&
        px144.scale==2 && std::fabs(mm.scale-25.4f/72.0f)<1e-6f && std::strcmp(mm.label,"mm")==0;
}

// after PhotoCraft (crates/doc/src/text.rs summary_follows_first_run).
static bool textSummaryFollowsFirstStyleRun() {
    Text t; t.str="ab"; TextStyle style; style.font="Example Family"; style.size=17; style.tracking=42; style.leading=1.4f;
    t.runs={{2,style}}; t.syncSummary();
    return t.font==style.font && t.size==style.size && t.tracking==style.tracking && t.leading==style.leading;
}

// Project persistence must retain the editable character and paragraph runs, not only their summary.
static bool richTextRunsSurviveProjectRoundTrip() {
    Doc d=newDoc(40,30,false); Text t; t.str="Run persistence";
    TextStyle s; s.font="Family A"; s.size=23; s.bold=true; t.runs={{4,s},{t.str.size()-4,TextStyle{}}};
    ParagraphStyle p; p.align=2; p.spaceAfter=5; t.paragraphs={{t.str.size(),p}};
    Fill f; f.kind=FILL_SOLID; addTextLayer(d,t,f);
    const auto path=std::filesystem::temp_directory_path()/"chimera-rich-text-runs.chimera";
    std::string error; Doc loaded; const bool ok=saveProject(d,path.u8string(),error)&&openDoc(path.u8string(),loaded,error);
    std::error_code ec; std::filesystem::remove(path,ec);
    if(!ok) return false;
    const auto layer=std::find_if(loaded.layers.begin(),loaded.layers.end(),[](const Layer& l){return l.isText();});
    return layer!=loaded.layers.end() && layer->text.runs.size()==2 && layer->text.runs[0].bytes==4 &&
        layer->text.runs[0].style.font==s.font && layer->text.runs[0].style.size==23 && layer->text.runs[0].style.bold &&
        layer->text.paragraphs.size()==1 && layer->text.paragraphs[0].style.align==2 && layer->text.paragraphs[0].style.spaceAfter==5;
}

// after PhotoCraft (crates/doc/src/lib.rs TextLayer::paragraph_runs trailing empty paragraph).
static bool trailingEmptyParagraphKeepsItsStyle() {
    Text t; t.str="line\n"; ParagraphStyle first; first.align=1; ParagraphStyle last; last.align=2;
    t.paragraphs={{t.str.size(),first},{0,last}};
    const auto runs=t.normalizedParagraphs();
    return runs.size()==2 && runs[0].bytes==t.str.size() && runs[0].style.align==1 &&
        runs[1].bytes==0 && runs[1].style.align==2;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs recent font cap tests).
static bool recentFontsMoveForwardAndRespectCaps() {
    std::vector<std::string> recent;
    for(const char* f:{"A","B","C"}) noteRecentFont(recent,f,8);
    if(recent!=std::vector<std::string>({"C","B","A"})) return false;
    noteRecentFont(recent,"D",2);
    if(recent!=std::vector<std::string>({"D","C"})) return false;
    noteRecentFont(recent,"C",2);
    if(recent!=std::vector<std::string>({"C","D"})) return false;
    trimRecentFonts(recent,1);
    if(recent!=std::vector<std::string>({"C"})) return false;
    noteRecentFont(recent,"E",0);
    return recent.empty();
}

// ---------- Warp Text, after PhotoCraft (crates/geom/src/warp/tests.rs, crates/text/src/warp.rs tests) ----------
// styles_parse_and_round_trip_names, short_ids_round_trip_with_psd_styles, styles_resolve_and_none_is_identity
static bool warpStylesParseAndRoundTrip() {
    for (int s = 0; s < StyleWarp::COUNT; ++s)
        if (StyleWarp::parse(StyleWarp::id(s)) != s || StyleWarp::parse(StyleWarp::psdName(s)) != s || StyleWarp::parse(StyleWarp::label(s)) != s) return false;
    return StyleWarp::parse("spiral") == -1 && StyleWarp::parse("Arc") == StyleWarp::ARC && StyleWarp::parse("warpTwist") == StyleWarp::TWIST &&
           StyleWarp::parse("none") == StyleWarp::NONE && StyleWarp::parse("Arc Lower") == StyleWarp::ARC_LOWER &&
           std::string(StyleWarp::id(StyleWarp::FLAG)) == "flag" && std::string(StyleWarp::psdName(StyleWarp::NONE)) == "warpNone";
}
// presets_at_bend_zero_are_identity; and None, or all zero, is no warp
static bool warpPresetsAtBendZeroAreIdentity() {
    const double B[4] = {10, 20, 110, 70};
    for (int s = StyleWarp::ARC; s < StyleWarp::COUNT; ++s) {
        const auto w = StyleWarp::Warp::make(s, 0, 0, 0, false, B);
        double x, y; w.apply(33, 44, x, y);
        if (w.active || x != 33 || y != 44) return false;
    }
    const double empty[4] = {0, 0, 0, 10};
    return !StyleWarp::Warp::make(StyleWarp::NONE, 50, 0, 0, false, B).active && !StyleWarp::Warp::make(StyleWarp::ARC, 50, 0, 0, false, empty).active;
}
// presets_match_photoshop: Photoshop 27.11's own renders, measured by PhotoCraft (within 1.5 px)
static bool warpPresetsMatchPhotoshop() {
    const double SQUARE[4] = {128, 128, 384, 384}, WIDE[4] = {128, 208, 384, 304}, TALL[4] = {208, 128, 304, 384};
    struct Case { int style; double bend, hd, vd; bool vertical; const double* box; int n; double p[3][4]; };
    using S = StyleWarp::Style;
    const Case cases[] = {
        {S::ARC, 50, 0, 0, false, SQUARE, 3, {{272.5, 155.5, 296.5, 104.5}, {331.5, 182.5, 424.5, 168.5}, {259.5, 157.5, 264.5, 104.5}}},
        {S::ARC, -100, 0, 0, false, SQUARE, 3, {{277.5, 354.5, 344.5, 472.5}, {140.5, 218.5, 40.5, 168.5}, {172.5, 237.5, 56.5, 264.5}}},
        {S::FLAG, 50, 0, 0, false, SQUARE, 3, {{136.5, 143.5, 136.5, 120.5}, {136.5, 159.5, 136.5, 136.5}, {136.5, 175.5, 136.5, 152.5}}},
        {S::TWIST, -50, 0, 0, false, SQUARE, 3, {{148.5, 205.5, 152.5, 216.5}, {197.5, 212.5, 200.5, 232.5}, {134.5, 212.5, 136.5, 216.5}}},
        {S::SHELL_LOWER, 50, 0, 0, false, SQUARE, 3, {{248.5, 136.5, 248.5, 136.5}, {264.5, 136.5, 264.5, 136.5}, {232.5, 136.5, 232.5, 136.5}}},
        {S::FISH, -100, 0, 0, false, SQUARE, 3, {{296.5, 355.5, 296.5, 440.5}, {344.5, 298.5, 344.5, 344.5}, {328.5, 356.5, 328.5, 472.5}}},
        {S::BULGE, 50, 50, 0, false, SQUARE, 3, {{293.5, 147.5, 296.5, 88.5}, {293.5, 375.5, 296.5, 440.5}, {340.5, 281.5, 344.5, 296.5}}},
        {S::ARC, 50, 0, -50, false, SQUARE, 3, {{181.5, 350.5, 184.5, 328.5}, {291.5, 372.5, 280.5, 344.5}, {232.5, 349.5, 232.5, 312.5}}},
        {S::ARC, 50, 0, 0, true, SQUARE, 3, {{155.5, 272.5, 104.5, 296.5}, {182.5, 331.5, 168.5, 424.5}, {157.5, 259.5, 104.5, 264.5}}},
        {S::ARC, 50, 0, 0, false, WIDE, 2, {{144.5, 269.6, 120.5, 264.5}, {271.5, 220.42, 280.5, 168.5}}},
        {S::BULGE, 50, 0, 0, false, TALL, 2, {{249.11, 374.5, 248.5, 392.5}, {249.11, 360.5, 248.5, 376.5}}},
        {S::FLAG, 50, 0, 0, true, WIDE, 2, {{137.5, 296.42, 184.5, 296.5}, {153.5, 296.42, 200.5, 296.5}}},
        {S::RISE, 50, 0, 0, true, TALL, 2, {{250.97, 152.5, 344.5, 152.5}, {301.26, 264.5, 344.5, 264.5}}},
        {S::BULGE, 60, 20, -10, false, WIDE, 2, {{208.5, 224.15, 200.5, 184.5}, {219.5, 277.42, 216.5, 296.5}}},
        {S::ARC, 50, 30, 0, true, SQUARE, 2, {{331.5, 327.5, 296.5, 360.5}, {318.5, 240.5, 264.5, 232.5}}},
    };
    for (const Case& c : cases) {
        const auto w = StyleWarp::Warp::make(c.style, c.bend, c.hd, c.vd, c.vertical, c.box);
        for (int k = 0; k < c.n; ++k) {
            double x, y; w.apply(c.p[k][0], c.p[k][1], x, y);
            if (std::hypot(x - c.p[k][2], y - c.p[k][3]) >= 1.5) {
                fprintf(stderr, "  %s %g h%g v%g%s: (%g, %g) -> (%.1f, %.1f), Photoshop (%g, %g)\n", StyleWarp::label(c.style), c.bend, c.hd, c.vd,
                        c.vertical ? " vertical" : "", c.p[k][0], c.p[k][1], x, y, c.p[k][2], c.p[k][3]);
                return false;
            }
        }
    }
    return true;
}
// every_style_is_continuous_and_fixes_the_centre_column, arc_raises_the_middle_relative_to_the_ends,
// bulge_and_squeeze_change_height_in_the_middle (text bounds [0, -40, 200, 10])
static bool warpTextStylesBehaveAsPhotoCraft() {
    const double B[4] = {0, -40, 200, 10};
    auto at = [&](int s, double bend, double x, double y) { double ox, oy; StyleWarp::Warp::make(s, bend, 0, 0, false, B).apply(x, y, ox, oy); return std::array<double, 2>{ox, oy}; };
    for (int s = StyleWarp::ARC; s < StyleWarp::COUNT; ++s) {
        const auto p = at(s, 50, 100, -15), q = at(s, 0.5, 20, 0);
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || std::fabs(q[0] - 20) >= 2 || std::fabs(q[1]) >= 2) return false;
    }
    const auto mid = at(StyleWarp::ARC, 50, 100, -15), end = at(StyleWarp::ARC, 50, 0, -15), corner = at(StyleWarp::ARC, 50, 0, 10);
    if (std::fabs(corner[0]) > 1e-9 || std::fabs(corner[1] - 10) > 1e-9 || !(mid[1] < -15) || !(end[1] > mid[1] + 5) || !(end[0] < 0)) return false;
    if (!(at(StyleWarp::ARC, -50, 0, -15)[1] < -20)) return false;
    if (!(at(StyleWarp::BULGE, 50, 100, -40)[1] < -50)) return false;
    return at(StyleWarp::SQUEEZE, 50, 0, -15)[0] > 10 && at(StyleWarp::SQUEEZE, 50, 100, -40)[1] < -40;
}
// Warp Text on a layer: drawn bent (and the flat text unchanged), saved and read back, older projects with no warp,
// a style Chimera doesn't know kept but drawn flat, and path text following its path instead
static bool warpTextRendersAndPersists() {
    Text flat; flat.str = "Warped"; flat.size = 48; flat.x = 30; flat.y = 60;
    Text arc = flat; arc.warpStyle = "warpArc"; arc.warpBend = 50;
    std::vector<float> flatInk, arcInk; float flatBox[4], arcBox[4];
    if (!textCoverage(flat, 260, 200, flatInk, flatBox) || !textCoverage(arc, 260, 200, arcInk, arcBox)) return false;
    float flatSum = 0, arcSum = 0; for (float v : flatInk) flatSum += v; for (float v : arcInk) arcSum += v;
    if (flatInk == arcInk || arcSum < flatSum * 0.6f || arcSum > flatSum * 1.6f) return false;   // bent, about as much ink
    if (!(arcBox[1] < flatBox[1] - 3)) return false;                                            // the middle rises above the flat text
    Text zero = arc; zero.warpBend = 0; std::vector<float> zeroInk; float zeroBox[4];
    if (!textCoverage(zero, 260, 200, zeroInk, zeroBox) || zeroInk != flatInk) return false;   // bend 0 is no warp
    Text decoded; if (!decoded.load(arc.save())) return false;
    if (decoded.warpStyle != "warpArc" || decoded.warpBend != 50 || !decoded.warpHorizontal || decoded.str != arc.str) return false;
    Text vertical = arc; vertical.warpHorizontal = false; vertical.warpHDistort = 20; vertical.warpVDistort = -10;
    if (!decoded.load(vertical.save()) || decoded.warpHorizontal || decoded.warpHDistort != 20 || decoded.warpVDistort != -10) return false;
    Text old; if (!old.load("text2 41 - - 48 10 20 0 0 0 1.2 0 0 1 1 0 0 0 0 -1") || old.warped()) return false;
    Text unknown = flat; unknown.warpStyle = "warpCustom"; unknown.warpBend = 30; std::vector<float> unknownInk; float unknownBox[4];
    if (!textCoverage(unknown, 260, 200, unknownInk, unknownBox) || unknownInk != flatInk) return false;
    if (!decoded.load(unknown.save()) || decoded.warpStyle != "warpCustom") return false;
    return true;
}
// ---------- Area Type tests, ported from PhotoCraft (crates/text/src/area.rs & crates/text/src/tests.rs) ----------

struct AreaPt { float x, y; };
static Subpath areaSubPoly(const std::vector<AreaPt>& pts, int op = PATH_COMBINE, bool closed = true) {
    Subpath sp; sp.closed = closed; sp.op = op;
    for (const auto& p : pts) {
        Knot k; k.ax = k.ix = k.ox = p.x; k.ay = k.iy = k.oy = p.y;
        sp.knots.push_back(k);
    }
    return sp;
}
static BezierPath areaPolyPath(const std::vector<AreaPt>& pts) {
    return {areaSubPoly(pts)};
}
static Knot areaSmoothKnot(float x, float y, float ix, float iy, float ox, float oy) {
    Knot k; k.ax = x; k.ay = y; k.ix = ix; k.iy = iy; k.ox = ox; k.oy = oy; k.smooth = true; return k;
}
static Subpath areaEllipseSub(float x, float y, float w, float h) {
    const float rx = w * 0.5f, ry = h * 0.5f, cx = x + rx, cy = y + ry;
    const float kx = 0.55228475f * rx, ky = 0.55228475f * ry;
    Subpath sp; sp.closed = true; sp.op = PATH_COMBINE;
    sp.knots = {
        areaSmoothKnot(cx, y, cx - kx, y, cx + kx, y),
        areaSmoothKnot(x + w, cy, x + w, cy - ky, x + w, cy + ky),
        areaSmoothKnot(cx, y + h, cx + kx, y + h, cx - kx, y + h),
        areaSmoothKnot(x, cy, x, cy + ky, x, cy - ky),
    };
    return sp;
}
static bool areaSpanClose(std::pair<float, float> a, float l, float r) {
    return std::fabs(a.first - l) < 0.01f && std::fabs(a.second - r) < 0.01f;
}

// after PhotoCraft (crates/text/src/area.rs many_disjoint_components_union_like_the_pairwise_fold)
static bool areaManyDisjointComponentsUnion() {
    BezierPath cols;
    cols.reserve(2000);
    for (int i = 0; i < 2000; ++i) {
        const float x = (float)i * 3.0f + ((i % 2 == 1) ? -2.5f : 0.0f);
        cols.push_back(areaSubPoly({{x, 0}, {x + 1, 0}, {x + 1, 100}, {x, 100}}, PATH_COMBINE));
    }
    const auto a = AreaShape::create(cols, false);
    if (!a) return false;
    const auto got = a->spans(10.0f, 20.0f, 0.0f);
    if (got.size() != 1000) return false;
    for (size_t k = 0; k < got.size(); ++k) {
        const float x = (float)k * 6.0f;
        if (std::fabs(got[k].first - x) >= 1e-3f || std::fabs(got[k].second - x - 1.5f) >= 1e-3f) return false;
    }
    std::vector<std::pair<float, float>> more = {{5.0f, 5.0f}, {1.0f, 2.0f}};
    const auto merged = AreaShape::unionAll({{0.0f, 1.0f}}, more);
    return merged.size() == 1 && merged[0].first == 0.0f && merged[0].second == 2.0f;
}

// after PhotoCraft (crates/text/src/area.rs rectangle_band_is_its_width)
static bool areaRectangleBandIsItsWidth() {
    const auto a = AreaShape::create(areaPolyPath({{0, 0}, {100, 0}, {100, 50}, {0, 50}}), false);
    if (!a) return false;
    if (a->bounds[0] != 0 || a->bounds[1] != 0 || a->bounds[2] != 100 || a->bounds[3] != 50) return false;
    const auto s = a->spans(10.0f, 20.0f, 1.0f);
    return s.size() == 1 && areaSpanClose(s[0], 0.0f, 100.0f) && a->spans(40.0f, 60.0f, 1.0f).empty();
}

// after PhotoCraft (crates/text/src/area.rs triangle_band_is_its_narrowest_row)
static bool areaTriangleBandIsNarrowestRow() {
    const auto a = AreaShape::create(areaPolyPath({{50, 0}, {100, 100}, {0, 100}}), false);
    if (!a) return false;
    const auto s = a->spans(40.0f, 60.0f, 1.0f);
    return s.size() == 1 && areaSpanClose(s[0], 30.0f, 70.0f) && a->spans(5.0f, 10.0f, 20.0f).empty();
}

// after PhotoCraft (crates/text/src/area.rs hole_splits_the_row)
static bool areaHoleSplitsTheRow() {
    const Subpath outer = areaSubPoly({{0, 0}, {100, 0}, {100, 100}, {0, 100}});
    const Subpath hole = areaSubPoly({{40, 40}, {60, 40}, {60, 60}, {40, 60}}, PATH_SUBTRACT);
    const auto a = AreaShape::create({outer, hole}, false);
    if (!a) return false;
    const auto s = a->spans(45.0f, 55.0f, 1.0f);
    if (s.size() != 2 || !areaSpanClose(s[0], 0, 40) || !areaSpanClose(s[1], 60, 100)) return false;
    const Subpath joined = areaSubPoly({{40, 40}, {60, 40}, {60, 60}, {40, 60}}, PATH_JOIN);
    const auto eo = AreaShape::create({outer, joined}, false, true);
    return eo && eo->spans(45.0f, 55.0f, 1.0f).size() == 2;
}

// after PhotoCraft (crates/text/src/area.rs intersect_and_exclude_follow_photoshop_ops)
static bool areaIntersectAndExcludeFollowOps() {
    const Subpath a = areaSubPoly({{0, 0}, {60, 0}, {60, 10}, {0, 10}});
    const Subpath bi = areaSubPoly({{40, 0}, {100, 0}, {100, 10}, {40, 10}}, PATH_INTERSECT);
    const Subpath bx = areaSubPoly({{40, 0}, {100, 0}, {100, 10}, {40, 10}}, PATH_EXCLUDE);
    const auto ai = AreaShape::create({a, bi}, false);
    const auto ax = AreaShape::create({a, bx}, false);
    if (!ai || !ax) return false;
    const auto i = ai->spans(2.0f, 8.0f, 1.0f);
    const auto x = ax->spans(2.0f, 8.0f, 1.0f);
    return i.size() == 1 && areaSpanClose(i[0], 40, 60) &&
           x.size() == 2 && areaSpanClose(x[0], 0, 40) && areaSpanClose(x[1], 60, 100);
}

// after PhotoCraft (crates/text/src/area.rs curves_are_flattened)
static bool areaCurvesAreFlattened() {
    const auto a = AreaShape::create({areaEllipseSub(0, 0, 100, 100)}, false);
    if (!a) return false;
    const auto s = a->spans(49.0f, 51.0f, 1.0f);
    return s.size() == 1 && s[0].first < 1.0f && s[0].second > 99.0f && a->contains(50.0f, 50.0f) && !a->contains(3.0f, 3.0f);
}

// after PhotoCraft (crates/text/src/area.rs combined_overlap_hides_inner_edges)
static bool areaCombinedOverlapHidesInnerEdges() {
    const Subpath tail = areaSubPoly({{120, 64}, {180, 64}, {230, 210}}, PATH_COMBINE);
    const auto a = AreaShape::create({areaEllipseSub(0, 0, 260, 160), tail}, false);
    if (!a) return false;
    for (float y0 : {56.0f, 70.0f, 90.0f, 110.0f, 120.0f}) {
        const auto s = a->spans(y0, y0 + 18.0f, 1.0f);
        if (s.size() != 1) return false;
        const float dy = std::max(std::fabs(y0 - 80.0f), std::fabs(y0 + 18.0f - 80.0f));
        const float half = 130.0f * std::sqrt(1.0f - (dy / 80.0f) * (dy / 80.0f));
        if (std::fabs(s[0].first - (130.0f - half)) >= 0.5f || std::fabs(s[0].second - (130.0f + half)) >= 0.5f) return false;
    }
    const auto s1 = a->spans(130.0f, 148.0f, 1.0f);
    const auto s2 = a->spans(165.0f, 183.0f, 1.0f);
    return s1.size() == 1 && s1[0].second > 202.0f && s2.size() == 1 && s2[0].first > 190.0f && s2[0].second < 220.0f;
}

// after PhotoCraft (crates/text/src/area.rs component_without_edges_is_left_out)
static bool areaComponentWithoutEdgesLeftOut() {
    const Subpath rect = areaSubPoly({{0, 0}, {100, 0}, {100, 50}, {0, 50}});
    const Subpath open = areaSubPoly({{10, 10}, {90, 40}}, PATH_INTERSECT, false);
    const auto a = AreaShape::create({rect, open}, false);
    if (!a) return false;
    const auto s = a->spans(10.0f, 20.0f, 1.0f);
    return s.size() == 1 && areaSpanClose(s[0], 0, 100);
}

// after PhotoCraft (crates/text/src/area.rs too_many_components_give_no_area)
static bool areaTooManyComponentsGiveNoArea() {
    auto square = [](size_t i) {
        const float x = (float)(i % 100) * 3.0f, y = (float)(i / 100) * 3.0f;
        return areaSubPoly({{x, y}, {x + 2, y}, {x + 2, y + 2}, {x, y + 2}});
    };
    BezierPath atCap; atCap.reserve(AreaShape::MAX_COMPONENTS);
    for (size_t i = 0; i < AreaShape::MAX_COMPONENTS; ++i) atCap.push_back(square(i));
    if (!AreaShape::create(atCap, false).has_value()) return false;
    atCap.push_back(square(AreaShape::MAX_COMPONENTS));
    return !AreaShape::create(atCap, false).has_value();
}

// after PhotoCraft (crates/text/src/area.rs path_bounds_need_finite_small_points)
static bool areaPathBoundsNeedFiniteSmallPoints() {
    float b[4] = {};
    if (!AreaShape::pathBounds(areaPolyPath({{1, 2}, {30, 2}, {30, 40}}), b)) return false;
    if (b[0] != 1 || b[1] != 2 || b[2] != 30 || b[3] != 40) return false;
    if (AreaShape::pathBounds({}, b)) return false;
    const float bads[4] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                           -std::numeric_limits<float>::infinity(), 2e7f};
    for (float bad : bads) {
        if (AreaShape::pathBounds(areaPolyPath({{0, 0}, {10, bad}, {10, 10}}), b)) return false;
        if (AreaShape::pathBounds(areaPolyPath({{bad, 0}, {10, 0}, {10, 10}}), b)) return false;
    }
    return true;
}

// after PhotoCraft (crates/text/src/area.rs next_row_skips_the_narrow_top)
static bool areaNextRowSkipsNarrowTop() {
    const auto a = AreaShape::create(areaPolyPath({{50, 0}, {100, 100}, {0, 100}}), false);
    if (!a) return false;
    float b = 0; std::vector<std::pair<float, float>> s;
    if (!a->nextRow(8.0f, 8.0f, 2.0f, 30.0f, b, s)) return false;
    if (std::fabs(b - 38.0f) > 0.51f || s.empty() || s[0].second - s[0].first < 30.0f) return false;
    return !a->nextRow(99.0f, 8.0f, 2.0f, 1.0f, b, s);
}

// after PhotoCraft (crates/text/src/area.rs next_row_from_far_above_still_finds_rows)
static bool areaNextRowFromFarAboveFindsRows() {
    const auto a = AreaShape::create(areaPolyPath({{0, 0}, {100, 0}, {100, 50}, {0, 50}}), false);
    if (!a) return false;
    float b = 0; std::vector<std::pair<float, float>> s;
    return a->nextRow(-1000.0f, 8.0f, 2.0f, 10.0f, b, s) && std::fabs(b - 8.0f) < 0.6f && !s.empty() && areaSpanClose(s[0], 0, 100);
}

// after PhotoCraft (crates/text/src/area.rs tall_edge_survives_rounding_at_its_end)
static bool areaTallEdgeSurvivesRounding() {
    const auto a = AreaShape::create(areaPolyPath({{0.0f, -1898.2166f}, {10.0f, 212.32651f}, {0.0f, 212.32651f}}), false);
    if (!a) return false;
    const float y = 212.32649f;
    if (!a->contains(5.0f, y)) return false;
    const auto s = a->spans(y, y, 1.0f);
    return s.size() == 1 && s[0].first < 0.01f && s[0].second > 9.9f;
}

// after PhotoCraft (crates/text/src/area.rs slanted_hole_is_never_spanned)
static bool areaSlantedHoleNeverSpanned() {
    const Subpath outer = areaSubPoly({{0, 0}, {100, 0}, {100, 100}, {0, 100}});
    const Subpath stripSub = areaSubPoly({{5, 0}, {8, 0}, {98, 100}, {95, 100}}, PATH_SUBTRACT);
    const Subpath stripJoin = areaSubPoly({{5, 0}, {8, 0}, {98, 100}, {95, 100}}, PATH_JOIN);
    const auto a1 = AreaShape::create({outer, stripSub}, false, false);
    const auto a2 = AreaShape::create({outer, stripJoin}, false, true);
    if (!a1 || !a2) return false;
    for (const AreaShape* a : {&*a1, &*a2}) {
        const auto s = a->spans(40.0f, 60.0f, 1.0f);
        if (s.empty()) return false;
        for (const auto& iv : s) if (!(iv.second <= 50.0f || iv.first >= 53.0f)) return false;
    }
    return true;
}

// after PhotoCraft (crates/text/src/area.rs vertical_maps_columns_right_to_left)
static bool areaVerticalMapsColumnsRightToLeft() {
    const auto a = AreaShape::create(areaPolyPath({{0, 0}, {100, 0}, {100, 50}, {0, 50}}), true);
    if (!a) return false;
    if (a->bounds[0] != 0 || a->bounds[1] != -100 || a->bounds[2] != 50 || a->bounds[3] != 0) return false;
    const auto s = a->spans(-60.0f, -40.0f, 1.0f);
    return s.size() == 1 && areaSpanClose(s[0], 0, 50);
}

// after PhotoCraft (crates/text/src/area.rs degenerate_and_hostile_paths_give_no_area)
static bool areaDegenerateAndHostilePathsGiveNoArea() {
    if (AreaShape::create({}, false).has_value()) return false;
    if (AreaShape::create({areaSubPoly({{0, 0}, {10, 10}, {0, 10}}, PATH_COMBINE, false)}, false).has_value()) return false;
    if (AreaShape::create(areaPolyPath({{0, 0}, {10, 0}, {20, 0}}), false).has_value()) return false;
    if (AreaShape::create(areaPolyPath({{0, 0}, {std::numeric_limits<float>::quiet_NaN(), 0}, {5, 5}}), false).has_value()) return false;
    if (AreaShape::create(areaPolyPath({{0, 0}, {std::numeric_limits<float>::infinity(), 0}, {5, 5}}), false).has_value()) return false;
    if (AreaShape::create(areaPolyPath({{0, 0}, {10, 0}, {10, 10}}), false, false, true).has_value()) return false;
    std::vector<AreaPt> many;
    many.reserve(AreaShape::MAX_EDGES + 10);
    for (size_t i = 0; i < AreaShape::MAX_EDGES + 10; ++i)
        many.push_back({std::cos((float)i) * 50.0f, std::sin((float)i) * 50.0f});
    if (AreaShape::create(areaPolyPath(many), false).has_value()) return false;
    if (AreaShape::create(areaPolyPath({{0, 0}, {1e8f, 0}, {5, 5}}), false).has_value()) return false;
    const auto a = AreaShape::create(areaPolyPath({{0, 0}, {10, 0}, {10, 10}}), false);
    if (!a) return false;
    float b = 0; std::vector<std::pair<float, float>> s;
    return a->spans(std::numeric_limits<float>::quiet_NaN(), 5.0f, 1.0f).empty() &&
           a->spans(5.0f, 1.0f, 1.0f).empty() &&
           !a->nextRow(std::numeric_limits<float>::infinity(), 1.0f, 1.0f, 1.0f, b, s);
}

static bool areaAssertLinesInside(const TextLayoutInfo& l, const BezierPath& path, bool evenOdd = false) {
    const auto a = AreaShape::create(path, false, evenOdd);
    if (!a) return false;
    for (const auto& line : l.lines) {
        const auto sp = a->spans(line.baseline - line.ascent, line.baseline + line.descent, 0.0f);
        bool ok = false;
        for (const auto& iv : sp) if (line.x0 >= iv.first - 0.5f && line.x1 <= iv.second + 0.5f) { ok = true; break; }
        if (!ok) return false;
    }
    return true;
}

// after PhotoCraft (crates/text/src/tests.rs area_text_stays_inside_an_ellipse, area_overflow_is_hidden,
// area_overflow_at_the_narrow_bottom_is_hidden, area_overflow_in_a_later_paragraph_is_hidden)
static bool areaTextStaysInsideEllipseAndHidesOverflow() {
    const std::string bubble = "Well, that went better than expected. Now where did the cat hide the keys this time?";
    const BezierPath ell = {areaEllipseSub(0, 0, 260, 160)};
    // Segoe UI at 24px pixel-height matches Inter 18pt visual metrics; narrow ellipse top is skipped.
    Text t; t.str = bubble; t.size = 24; t.font = defaultFont(); t.path = ell; t.areaText = true;
    TextLayoutInfo l;
    if (!textLayout(t, l) || l.lines.size() < 4 || !areaAssertLinesInside(l, ell)) return false;
    if (!(l.lines[0].baseline - l.lines[0].ascent > 1.0f)) return false;
    for (size_t i = 1; i < l.lines.size(); ++i)
        if (l.lines[i].baseline < l.lines[i - 1].baseline || l.lines[i].startByte < l.lines[i - 1].endByte) return false;
    const float wMid = l.lines[l.lines.size() / 2].x1 - l.lines[l.lines.size() / 2].x0;
    const float wFirst = l.lines[0].x1 - l.lines[0].x0;
    if (!(wMid > wFirst)) return false;

    // Overflow at the narrow bottom of a full bubble is hidden.
    std::string longWords;
    for (int i = 0; i < 8; ++i) longWords += "Unfortunately the misunderstanding between representatives continued indefinitely. ";
    Text ov; ov.str = longWords; ov.size = 18; ov.font = defaultFont(); ov.path = {areaEllipseSub(0, 0, 180, 140)}; ov.areaText = true;
    if (!textLayout(ov, l) || l.lines.empty() || l.lines.back().endByte >= ov.str.size() || !areaAssertLinesInside(l, ov.path)) return false;

    // Overflow in a later paragraph inside a funnel is also hidden.
    const BezierPath funnel = areaPolyPath({{0, 0}, {300, 0}, {150, 300}});
    for (int n = 10; n <= 90; n += 20) {
        std::string txt;
        for (int i = 0; i < n; ++i) txt += "cat ";
        txt += "\nmisunderstanding and more";
        Text fn; fn.str = txt; fn.size = 16; fn.font = defaultFont(); fn.path = funnel; fn.areaText = true;
        if (!textLayout(fn, l) || !areaAssertLinesInside(l, funnel)) return false;
    }
    return true;
}

// after PhotoCraft (crates/text/src/tests.rs area_lines_center_in_their_span, horizontally_scaled_area_text_stays_inside_its_spans,
// area_stacks_paragraphs_with_leading_and_space_before, area_justify_fills_each_span_but_the_last_line)
static bool areaTextAlignsJustifiesAndStacksParagraphs() {
    const std::string bubble = "Well, that went better than expected. Now where did the cat hide the keys this time?";
    const BezierPath diamond = areaPolyPath({{100, 0}, {200, 100}, {100, 200}, {0, 100}});
    Text c; c.str = bubble; c.size = 12; c.font = defaultFont(); c.align = 1; c.path = diamond; c.areaText = true;
    TextLayoutInfo l;
    if (!textLayout(c, l) || l.lines.size() < 3) return false;
    for (const auto& ln : l.lines) if (std::fabs((ln.x0 + ln.x1) * 0.5f - 100.0f) >= 1.5f) return false;

    // Horizontally scaled area text stays inside its spans.
    Text sc; sc.str = bubble; sc.size = 12; sc.font = defaultFont(); sc.path = {areaEllipseSub(0, 0, 240, 200)}; sc.areaText = true;
    TextStyle st; st.font = sc.font; st.size = 12; st.horizontalScale = 1.5f;
    sc.runs = {{sc.str.size(), st}};
    if (!textLayout(sc, l) || l.lines.size() < 3 || !areaAssertLinesInside(l, sc.path)) return false;

    // Paragraph stacking with leading and space before.
    Text p; p.str = "First paragraph of the bubble text.\nSecond paragraph goes right after it.";
    p.size = 12; p.font = defaultFont(); p.path = areaPolyPath({{0, 0}, {120, 0}, {120, 300}, {0, 300}}); p.areaText = true;
    ParagraphStyle ps; ps.spaceBefore = 6.0f; ps.autoLeading = 1.2f;
    p.paragraphs = {{p.str.size(), ps}};
    if (!textLayout(p, l) || !areaAssertLinesInside(l, p.path)) return false;
    std::vector<TextLineInfo> p0, p1;
    for (const auto& ln : l.lines) (ln.paragraph == 0 ? p0 : p1).push_back(ln);
    if (p0.size() < 2 || p1.size() < 2) return false;
    const size_t second = p.str.find('\n') + 1;
    const float leading = 1.2f * 12.0f;
    if (p1[0].startByte != second || std::fabs((p1[0].baseline - p0.back().baseline) - (leading + 6.0f)) >= 1.0f) return false;
    if (l.lines.back().endByte != p.str.size()) return false;

    // Justify Left fills each span except the last line.
    Text j; j.str = bubble + " " + bubble; j.size = 12; j.font = defaultFont();
    j.path = {areaEllipseSub(0, 0, 260, 160)}; j.areaText = true;
    ParagraphStyle jps; jps.align = 3; j.paragraphs = {{j.str.size(), jps}};
    if (!textLayout(j, l) || l.lines.size() < 4 || !areaAssertLinesInside(l, j.path)) return false;
    const auto a = AreaShape::create(j.path, false);
    if (!a) return false;
    for (size_t i = 0; i + 1 < l.lines.size(); ++i) {
        const auto sp = a->spans(l.lines[i].baseline - l.lines[i].ascent, l.lines[i].baseline + l.lines[i].descent, 0.0f);
        if (sp.empty()) return false;
        if (std::fabs(l.lines[i].x0 - sp[0].first) >= 1.0f || l.lines[i].x1 < sp[0].second - 12.0f) return false;
    }
    const auto lastSp = a->spans(l.lines.back().baseline - l.lines.back().ascent, l.lines.back().baseline + l.lines.back().descent, 0.0f);
    return !lastSp.empty() && std::fabs(l.lines.back().x0 - lastSp[0].first) < 1.0f && l.lines.back().x1 < lastSp[0].second - 12.0f;
}

// after PhotoCraft (crates/text/src/tests.rs area_rows_split_around_a_hole,
// area_word_skips_a_narrow_span_for_a_wider_one_on_the_same_row,
// area_word_wider_than_every_span_overflows_instead_of_hiding_the_text,
// area_without_room_lays_out_nothing_and_a_bad_path_lays_out_as_point_text)
static bool areaTextSplitsAroundHoleAndSkipsNarrowSpan() {
    const std::string bubble = "Well, that went better than expected. Now where did the cat hide the keys this time? ";
    std::string rep; for (int i = 0; i < 10; ++i) rep += bubble;
    const BezierPath holed = {areaSubPoly({{0, 0}, {300, 0}, {300, 300}, {0, 300}}),
                              areaSubPoly({{120, 100}, {180, 100}, {180, 200}, {120, 200}}, PATH_SUBTRACT)};
    Text t; t.str = rep; t.size = 16; t.font = defaultFont(); t.path = holed; t.areaText = true;
    TextLayoutInfo l;
    if (!textLayout(t, l) || !areaAssertLinesInside(l, holed)) return false;
    bool foundSplit = false;
    for (size_t i = 0; i + 1 < l.lines.size(); ++i) {
        if (std::fabs(l.lines[i].baseline - l.lines[i + 1].baseline) < 1e-3f &&
            l.lines[i].x1 <= 120.5f && l.lines[i + 1].x0 >= 179.5f) { foundSplit = true; break; }
    }
    if (!foundSplit) return false;

    // U-shape: wide word skips the 24 px left arm for the wide right arm on the same first row.
    const BezierPath uPath = areaPolyPath({{0, 0}, {24, 0}, {24, 150}, {80, 150}, {80, 0}, {300, 0}, {300, 200}, {0, 200}});
    Text u; u.str = "Wonderful things happen in speech bubbles every single day."; u.size = 16; u.font = defaultFont(); u.path = uPath; u.areaText = true;
    if (!textLayout(u, l) || l.lines.empty() || !areaAssertLinesInside(l, uPath)) return false;
    if (l.lines[0].startByte != 0 || l.lines[0].x0 < 79.5f || l.lines[0].baseline >= 30.0f || l.lines.back().endByte != u.str.size()) return false;

    // Word wider than every span overflows instead of hiding the text.
    const BezierPath cols = {areaSubPoly({{0, 0}, {40, 0}, {40, 200}, {0, 200}}),
                             areaSubPoly({{160, 0}, {200, 0}, {200, 200}, {160, 200}})};
    Text wide; wide.str = "Wonderfulness is a long word"; wide.size = 16; wide.font = defaultFont(); wide.path = cols; wide.areaText = true;
    if (!textLayout(wide, l) || l.lines.empty()) return false;
    if (!(l.lines[0].x1 - l.lines[0].x0 > 40.0f && l.lines[0].x1 - l.lines[0].x0 < 200.0f && l.lines[0].x0 >= -0.5f)) return false;
    if (l.lines.back().endByte != wide.str.size()) return false;

    // Too-short shape lays out nothing; bad (open) path falls back to point text.
    Text tiny; tiny.str = "Hello"; tiny.size = 40; tiny.font = defaultFont(); tiny.path = areaPolyPath({{0, 0}, {300, 0}, {300, 10}, {0, 10}}); tiny.areaText = true;
    if (!textLayout(tiny, l) || !l.lines.empty()) return false;
    Text open; open.str = "Hello"; open.size = 40; open.font = defaultFont(); open.path = {areaSubPoly({{0, 0}, {9, 9}}, PATH_COMBINE, false)}; open.areaText = true;
    Text pt; pt.str = "Hello"; pt.size = 40; pt.font = defaultFont();
    TextLayoutInfo lo, lp;
    return textLayout(open, lo) && textLayout(pt, lp) && lo.lines.size() == lp.lines.size();
}

// after PhotoCraft (crates/text/src/tests.rs vertical_area_text_stays_inside,
// crates/engine/src/cmd/type_area_cmds/tests.rs, crates/ui-egui/src/tools/type_tool/pointer.rs path_target)
static bool areaTextVerticalFillDetachPersistAndPathTarget() {
    const std::string bubble = "Well, that went better than expected. Now where did the cat hide the keys this time?";
    // Vertical area type stays inside its rectangle.
    Text v; v.str = bubble; v.size = 12; v.font = defaultFont(); v.vertical = true;
    v.path = areaPolyPath({{0, 0}, {120, 0}, {120, 200}, {0, 200}}); v.areaText = true;
    TextLayoutInfo vl;
    if (!textLayout(v, vl) || vl.lines.size() < 2 || vl.glyphPos.empty()) return false;
    for (const auto& g : vl.glyphPos) if (!(g.first > -1.0f && g.first < 121.0f && g.second > -1.0f && g.second < 201.0f)) return false;

    // typeFillPath maps document-space path into local text space, renders inside it, persists, and detaches to box text.
    Text ft; ft.str = bubble; ft.size = 18; ft.font = defaultFont(); ft.x = 100; ft.y = 100;
    const BezierPath docRect = areaPolyPath({{100, 100}, {300, 100}, {300, 250}, {100, 250}});
    if (!typeFillPath(ft, docRect) || !ft.areaText || ft.path.empty()) return false;
    if (std::fabs(ft.path[0].knots[0].ax) > 1e-4f || std::fabs(ft.path[0].knots[0].ay) > 1e-4f) return false;
    std::vector<float> cov; float ink[4] = {};
    if (!textCoverage(ft, 400, 300, cov, ink)) return false;
    if (!(ink[0] >= 99 && ink[2] <= 301 && ink[1] >= 99 && ink[3] <= 251 && ink[3] - ink[1] > 30)) return false;

    // Text::save / load round-trip keeps areaText, areaEvenOdd and path ops.
    Text decoded;
    if (!decoded.load(ft.save()) || !decoded.areaText || decoded.path.size() != 1 || decoded.path[0].knots.size() != 4) return false;

    // Detach turns area type into a paragraph box over the path's bounds.
    Text det = ft;
    if (!typeDetachFromPath(det) || det.areaText || det.pathText || std::fabs(det.x - 100.0f) > 0.01f || std::fabs(det.y - 100.0f) > 0.01f ||
        std::fabs(det.boxWidth - 200.0f) > 0.01f || std::fabs(det.boxHeight - 150.0f) > 0.01f) return false;

    // Type tool path_target: inside shape layer -> Area (1); on its outline -> OnPath (2); outside -> None (0);
    // inside closed work path -> Area (1) with shapeLayer == -1.
    Doc d = newDoc(400, 300, false);
    Shape ell; ell.kind = SHAPE_ELLIPSE; ell.x0 = 40; ell.y0 = 40; ell.x1 = 200; ell.y1 = 160;
    Fill sf; sf.kind = FILL_SOLID;
    addShapeLayer(d, ell, sf);
    int shIdx = -2;
    if (App::typePathTargetKind(d, 120, 100, false, 1.0f, &shIdx) != 1 || shIdx != d.active) return false;
    if (App::typePathTargetKind(d, 120, 40, false, 1.0f, &shIdx) != 2 || shIdx != d.active) return false;
    if (App::typePathTargetKind(d, 120, 40, true, 1.0f, &shIdx) == 2) return false; // vertical tool does not start OnPath
    if (App::typePathTargetKind(d, 350, 250, false, 1.0f, &shIdx) != 0) return false;
    d.workPath = areaPolyPath({{240, 60}, {360, 60}, {360, 180}, {240, 180}});
    if (App::typePathTargetKind(d, 300, 120, false, 1.0f, &shIdx) != 1 || shIdx != -1) return false;
    return true;
}

// after PhotoCraft (crates/text/src/tests.rs rtl_text_is_reordered):
// Auto detects LTR/RTL runs and reorders Hebrew right-to-left; forced RTL puts Latin left of Hebrew.
static bool rtlTextIsReordered() {
    Text t; t.size = 24; t.str = "abc \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D def";
    TextLayoutInfo l;
    if (!textLayout(t, l, 72.0f)) return false;
    std::vector<const TextClusterInfo*> heb;
    for (const auto& c : l.clusters) {
        if (c.startByte >= 4 && c.endByte <= 12) heb.push_back(&c);
    }
    if (heb.size() != 4) return false;
    for (const auto* c : heb) if (!c->rtl) return false;
    const TextClusterInfo* first = *std::min_element(heb.begin(), heb.end(),
        [](const TextClusterInfo* a, const TextClusterInfo* b) { return a->startByte < b->startByte; });
    for (const auto* c : heb) if (c->x > first->x + 1e-3f) return false;

    // Forced RTL paragraph: Latin run ends up to the left of the Hebrew.
    Text rtl; rtl.size = 24; rtl.str = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D abc";
    ParagraphStyle ps; ps.direction = TextDirection::Rtl;
    rtl.paragraphs = {{rtl.str.size(), ps}};
    if (!textLayout(rtl, l, 72.0f)) return false;
    const TextClusterInfo *a = nullptr, *shin = nullptr;
    for (const auto& c : l.clusters) {
        if (c.endByte > rtl.str.size()) return false;
        if (c.startByte == 0) shin = &c;
        if (c.endByte == c.startByte + 1 && rtl.str[c.startByte] == 'a') a = &c;
    }
    if (!a || !shin || !(a->x < shin->x)) return false;

    // Forced LTR paragraph on the same text: Hebrew stays to the left of the Latin run.
    Text ltr = rtl;
    ParagraphStyle lps; lps.direction = TextDirection::Ltr;
    ltr.paragraphs = {{ltr.str.size(), lps}};
    if (!textLayout(ltr, l, 72.0f)) return false;
    a = shin = nullptr;
    for (const auto& c : l.clusters) {
        if (c.startByte == 0) shin = &c;
        if (c.endByte == c.startByte + 1 && ltr.str[c.startByte] == 'a') a = &c;
    }
    return a && shin && shin->x < a->x;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs paragraph_direction_buttons_set_and_show_the_direction,
// crates/text/src/layout.rs hit_test_line, caret): per-paragraph direction edits, persistence and RTL caret/hit-test.
static bool paragraphDirectionEditsPerParagraphAndPersists() {
    Text t; t.size = 24; t.str = "first\n\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D abc";
    if (!App::typeSetParagraphStyle(t, 6, 6, 7, (float)(int)TextDirection::Rtl)) return false;
    const auto runs = t.normalizedParagraphs();
    if (runs.size() != 2 || runs[0].style.direction != TextDirection::Auto || runs[1].style.direction != TextDirection::Rtl) return false;
    // Save / load round-trip preserves direction.
    Text decoded;
    if (!decoded.load(t.save())) return false;
    const auto dRuns = decoded.normalizedParagraphs();
    if (dRuns.size() != 2 || dRuns[0].style.direction != TextDirection::Auto || dRuns[1].style.direction != TextDirection::Rtl) return false;
    // Editing inside the second paragraph preserves its RTL direction.
    if (!decoded.replaceText(decoded.str.size(), decoded.str.size(), "d")) return false;
    const auto eRuns = decoded.normalizedParagraphs();
    if (eRuns.size() != 2 || eRuns[1].style.direction != TextDirection::Rtl) return false;
    // Caret at byte 0 of an RTL cluster sits on its right edge (c.x + c.advance), and hitTestLine maps edges back.
    Text rtl; rtl.size = 24; rtl.str = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
    ParagraphStyle ps; ps.direction = TextDirection::Rtl;
    rtl.paragraphs = {{rtl.str.size(), ps}};
    TextLayoutInfo l;
    if (!textLayout(rtl, l, 72.0f) || l.clusters.size() != 4) return false;
    float cx0 = 0, top = 0, bot = 0, cxEnd = 0;
    l.caret(0, cx0, top, bot);
    l.caret(rtl.str.size(), cxEnd, top, bot);
    if (!(cx0 > cxEnd)) return false;
    if (l.hitTestLine(cx0 + 5.0f, (top + bot) * 0.5f) != 0) return false;
    if (l.hitTestLine(cxEnd - 5.0f, (top + bot) * 0.5f) != rtl.str.size()) return false;
    return true;
}

// UAX #9 Auto RTL detection, trailing punctuation in RTL, and RTL inside area type.
static bool bidiAutoPunctuationAndAreaRtl() {
    // Auto direction on Hebrew-first text resolves RTL base direction.
    Text autoRtl; autoRtl.size = 24; autoRtl.str = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D abc";
    TextLayoutInfo l;
    if (!textLayout(autoRtl, l, 72.0f)) return false;
    const TextClusterInfo *a = nullptr, *shin = nullptr;
    for (const auto& c : l.clusters) {
        if (c.startByte == 0) shin = &c;
        if (c.endByte == c.startByte + 1 && autoRtl.str[c.startByte] == 'a') a = &c;
    }
    if (!a || !shin || !(a->x < shin->x)) return false;

    // Forced RTL puts trailing neutral punctuation '!' on the visual left of "hello".
    Text punct; punct.size = 24; punct.str = "hello!";
    ParagraphStyle ps; ps.direction = TextDirection::Rtl;
    punct.paragraphs = {{punct.str.size(), ps}};
    if (!textLayout(punct, l, 72.0f)) return false;
    const TextClusterInfo *h = nullptr, *bang = nullptr;
    for (const auto& c : l.clusters) {
        if (c.startByte == 0) h = &c;
        if (c.startByte == 5) bang = &c;
    }
    if (!h || !bang || !(bang->x < h->x)) return false;

    // Area type with RTL paragraph reorders clusters inside the closed shape.
    Text area; area.size = 20; area.areaText = true; area.path = areaPolyPath({{0, 0}, {240, 0}, {240, 120}, {0, 120}});
    area.str = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D abc";
    area.paragraphs = {{area.str.size(), ps}};
    if (!textLayout(area, l, 72.0f)) return false;
    a = shin = nullptr;
    for (const auto& c : l.clusters) {
        if (c.startByte == 0) shin = &c;
        if (c.endByte == c.startByte + 1 && area.str[c.startByte] == 'a') a = &c;
    }
    return a && shin && a->x < shin->x;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs ime_preedit_is_replaced_by_each_update_and_commit_finalises):
// each preedit replaces the previous composition, commit finalises, cancel removes only preedit,
// and a stale preedit range drops the pending commit without corrupting committed text.
static bool imePreeditReplacedAndCommitFinalises() {
    Text t; t.size = 24; t.str = "Lorem Ipsum";
    TypeImeState ed; ed.anchor = 0; ed.caret = 11;
    if (!typeImeUpdate(t, ed, "\xE3\x81\xAB", false) || t.str != "\xE3\x81\xAB") return false;
    if (!typeImeUpdate(t, ed, "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93", false)) return false;
    if (!typeImeUpdate(t, ed, "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93\xE3\x81\x94", false)) return false;
    if (t.str != "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93\xE3\x81\x94" || !ed.hasPreedit || ed.preeditStart != 0 || ed.preeditLen != 4) return false;
    if (!typeImeUpdate(t, ed, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", true)) return false;
    if (t.str != "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" || ed.caret != 3 || ed.anchor != 3 || ed.hasPreedit) return false;
    // Next composition starts after committed text; cancelling removes it again.
    if (!typeImeUpdate(t, ed, "\xE3\x81\x82", false) || t.str != "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\x82") return false;
    if (!typeImeUpdate(t, ed, "", false) || t.str != "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" || ed.hasPreedit) return false;
    // Stale preedit range past end of text (e.g. after undo): invalidates and drops commit.
    ed.hasPreedit = true; ed.preeditStart = 10; ed.preeditLen = 5; ed.preeditText = "stale";
    if (typeImeUpdate(t, ed, "x", true) || t.str != "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" || ed.hasPreedit) return false;
    // Stale preedit whose range still fits in length but holds different text is also dropped.
    ed.hasPreedit = true; ed.preeditStart = 0; ed.preeditLen = 2; ed.preeditText = "\xE3\x81\x82\xE3\x81\x84";
    if (typeImeUpdate(t, ed, "y", true) || t.str != "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" || ed.hasPreedit) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs empty_ime_events_never_delete_the_selection):
// empty preedit and empty commit while not composing must leave text and selection untouched.
static bool emptyImeEventsNeverDeleteSelection() {
    Text t; t.size = 24; t.str = "hello world";
    TypeImeState ed; ed.anchor = 0; ed.caret = 5;
    if (typeImeUpdate(t, ed, "", false) || t.str != "hello world" || ed.anchor != 0 || ed.caret != 5) return false;
    if (typeImeUpdate(t, ed, "", true) || t.str != "hello world" || ed.anchor != 0 || ed.caret != 5) return false;
    if (!typeImeUpdate(t, ed, "\xE3\x81\x8B", false) || t.str != "\xE3\x81\x8B world") return false;
    if (!typeImeUpdate(t, ed, "", false) || t.str != " world" || ed.hasPreedit) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_tests.rs reversed_selection_keeps_its_direction_in_byte_offsets,
// ime_edit.rs ime_delete_chars, ime_delete_bytes): directional offsets, surrounding deletion and CJK rendering.
static bool imeDeleteSurroundingAndDirectionalOffsets() {
    Text t; t.size = 28; t.str = "a\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E""b";
    TypeImeState ed; ed.caret = 1; ed.anchor = 4;
    TypeImeOffsets off;
    if (!typeImeOffsets(t.str, ed, off) || off.cursorByte != 1 || off.anchorByte != 10) return false;
    // Delete 1 char before and 1 char after the active selection ("日本語" stays intact).
    if (!typeImeDeleteChars(t, ed, 1, 1) || t.str != "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E") return false;
    // Delete by UTF-8 bytes: 2 bytes before a 3-byte Japanese char leaves that char intact.
    t.str = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
    ed.caret = 1; ed.anchor = 2; ed.clearPreedit();
    if (typeImeDeleteBytes(t, ed, 2, 2) || t.str != "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E") return false;
    if (!typeImeDeleteBytes(t, ed, 3, 3) || t.str != "\xE6\x9C\xAC") return false;
    // CJK fallback font renders real ink even with the default Latin font.
    std::vector<float> cov; float box[4] = {};
    if (!textCoverage(t, 200, 120, cov, box, 72.0f)) return false;
    float sum = 0; for (float v : cov) sum += v;
    return sum > 10.0f;
}

// after PhotoCraft (crates/text/src/fonts.rs FaceInfo, crates/ui-egui/src/tools/type_tool/fonts.rs style_names):
// families group faces by typographic family, sort styles lightest-first, and resolve Bold/Italic files.
static bool fontFamilyStylesDiscoveryAndSelection() {
    const auto& fams = systemFontFamilies();
    if (fams.empty()) return false;
    const std::string defPath = defaultFont();
    const std::string defFam = fontFamilyOf(defPath);
    const auto styles = fontStylesForFamily(defFam);
    if (styles.empty()) return false;
    // Check sorting order within every family: non-decreasing weight, upright before italic at same weight.
    for (const auto& f : fams) {
        for (size_t i = 1; i < f.faces.size(); ++i) {
            const auto& a = f.faces[i - 1], &b = f.faces[i];
            if (a.weight > b.weight) return false;
            if (a.weight == b.weight && a.italic && !b.italic) return false;
        }
    }
    const std::string reg = fontPathForFamilyStyle(defFam, "Regular");
    const std::string bold = fontPathForFamilyStyle(defFam, "Bold");
    if (fontFamilyOf(reg) != defFam || fontFamilyOf(bold) != defFam) return false;
    const bool hasBold = std::find(styles.begin(), styles.end(), "Bold") != styles.end();
    if (hasBold && (reg == bold || fontStyleOf(bold) != "Bold")) return false;
    // Fallback to Regular when an unknown style is requested.
    if (fontPathForFamilyStyle(defFam, "NoSuchStyle123") != reg) return false;
    // Bold face produces more ink than Regular face.
    if (hasBold) {
        Text tr; tr.size = 36; tr.x = 10; tr.y = 20; tr.font = reg; tr.str = "Hello";
        Text tb = tr; tb.font = bold;
        std::vector<float> cr, cb; float br[4], bb[4];
        if (!textCoverage(tr, 200, 100, cr, br) || !textCoverage(tb, 200, 100, cb, bb)) return false;
        float sr = 0, sb = 0; for (float v : cr) sr += v; for (float v : cb) sb += v;
        if (!(sb > sr * 1.05f)) return false;
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs feature_on/numerals_style_of,
// crates/ui-egui/src/tools/type_tool/canvas_tests.rs character_panel_opentype_buttons_toggle_and_show_the_feature):
// OpenType feature toggles, selection scoping, Numerals radio states and text9 round-trip.
static bool openTypeFeatureTogglesNumeralsAndPersistence() {
    Text t; t.size = 24; t.str = "hello";
    if (!textFeatureOnAt(t, 0, "liga") || textFeatureOnAt(t, 0, "frac") || textFeatureOnAt(t, 0, "dlig")) return false;
    // Toggle frac on whole text, turn off liga, toggle swsh only on selection [1, 3).
    if (!textSetOpenTypeFeature(t, 0, 0, "frac", true) || !textFeatureOnAt(t, 0, "frac")) return false;
    if (!textSetOpenTypeFeature(t, 0, 0, "liga", false) || textFeatureOnAt(t, 0, "liga")) return false;
    if (!textSetOpenTypeFeature(t, 1, 3, "swsh", true)) return false;
    if (textFeatureOnAt(t, 0, "swsh") || !textFeatureOnAt(t, 1, "swsh") || !textFeatureOnAt(t, 2, "swsh") || textFeatureOnAt(t, 3, "swsh")) return false;
    // All 9 Numerals radio states round-trip cleanly.
    for (int i = 0; i <= (int)NumeralsStyle::TabularOldstyle; ++i) {
        const auto ns = (NumeralsStyle)i;
        Text n; n.str = "1234";
        textSetOpenTypeNumerals(n, 0, 0, ns);
        const auto got = textNumeralsStyleAt(n, 0);
        if (!got.has_value() || *got != ns) return false;
    }
    // Conflicting lnum + onum matches no Numerals preset.
    Text conflict; conflict.str = "1234";
    textSetOpenTypeFeature(conflict, 0, 0, "lnum", true);
    textSetOpenTypeFeature(conflict, 0, 0, "onum", true);
    if (textNumeralsStyleAt(conflict, 0).has_value()) return false;
    // Project serialization round-trips OpenType features and ligatures.
    if (!textSetOpenTypeFeature(t, 0, 5, "ss02", true)) return false;
    Text decoded;
    if (!decoded.load(t.save())) return false;
    return !textFeatureOnAt(decoded, 0, "liga") && textFeatureOnAt(decoded, 0, "frac") &&
           !textFeatureOnAt(decoded, 0, "swsh") && textFeatureOnAt(decoded, 1, "swsh") &&
           textFeatureOnAt(decoded, 2, "swsh") && !textFeatureOnAt(decoded, 3, "swsh") &&
           textFeatureOnAt(decoded, 4, "ss02");
}

// after PhotoCraft (crates/text/src/fonts.rs feature_records, crates/text/src/layout/style.rs):
// OpenType GSUB table inspection and real glyph substitution (Single / Ligature) on installed fonts.
static bool openTypeGsubShapingChangesGlyphs() {
    // Check Single substitution (onum vs lnum) on an installed font that exposes both or onum.
    std::string onumFont;
    for (const char* fam : {"Segoe UI", "Calibri", "Cambria", "Constantia", "Candara", "Georgia"}) {
        const std::string p = fontPathForFamilyStyle(fam, "Regular");
        if (fontHasOpenTypeFeature(p, "onum")) { onumFont = p; break; }
    }
    if (!onumFont.empty()) {
        Text lining; lining.font = onumFont; lining.size = 44; lining.x = 10; lining.y = 20; lining.str = "0123456789";
        textSetOpenTypeNumerals(lining, 0, 0, NumeralsStyle::Lining);
        Text oldstyle = lining;
        textSetOpenTypeNumerals(oldstyle, 0, 0, NumeralsStyle::Oldstyle);
        std::vector<float> c1, c2; float b1[4], b2[4];
        if (!textCoverage(lining, 320, 120, c1, b1) || !textCoverage(oldstyle, 320, 120, c2, b2)) return false;
        if (c1 == c2) return false;
    }
    // Check Ligature substitution (liga on vs off) on any installed font with Latin fi/fl ligatures.
    bool sawAnyLiga = false, sawMerged = false;
    for (const char* fam : {"Calibri", "Cambria", "Constantia", "Candara", "Corbel", "Gabriola", "Georgia", "Times New Roman", "Arial"}) {
        const std::string p = fontPathForFamilyStyle(fam, "Regular");
        if (!fontHasOpenTypeFeature(p, "liga")) continue;
        sawAnyLiga = true;
        Text on; on.font = p; on.size = 44; on.x = 10; on.y = 20; on.str = "fi fl ffi";
        Text off = on;
        textSetOpenTypeFeature(off, 0, 0, "liga", false);
        TextLayoutInfo lOn, lOff;
        if (!textLayout(on, lOn) || !textLayout(off, lOff)) return false;
        if (lOn.clusters.size() < lOff.clusters.size()) { sawMerged = true; break; }
    }
    return !sawAnyLiga || sawMerged;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs character_panel_preset_menus_list_the_reference_values,
// panel.rs SIZE_PRESETS, TRACKING_PRESETS, preset_label): exact preset lists and label formatting.
static bool characterPanelPresetsAndLabelsMatchPhotoCraft() {
    const auto& sizes = typeSizePresets();
    static const float expectedSizes[17] = {6, 8, 9, 10, 11, 12, 14, 16, 18, 24, 30, 36, 48, 60, 72, 150, 300};
    if (sizes.size() != 17) return false;
    for (size_t i = 0; i < 17; ++i) if (sizes[i] != expectedSizes[i]) return false;
    const auto& trk = typeTrackingPresets();
    if (trk.size() != 3 || trk[0].size() != 6 || trk[1].size() != 1 || trk[2].size() != 7) return false;
    if (trk[0].front() != -100.0f || trk[0].back() != -5.0f || trk[1][0] != 0.0f || trk[2].front() != 5.0f || trk[2].back() != 200.0f) return false;
    if (typePresetLabel(12.0f, "pt") != "12 pt" || typePresetLabel(12.50f, "pt") != "12.5 pt" ||
        typePresetLabel(-0.001f, "") != "0" || typePresetLabel(25.0f, "") != "25") return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs type_options, options_bar.rs apply_kerning):
// Kerning modes, Anti-Alias coverage modes (None binary edges vs Smooth/Strong) and text10 persistence.
static bool typeKerningAndAntiAliasModesAndPersistence() {
    Text t; t.size = 40; t.x = 10; t.y = 20; t.str = "AVATAR";
    if (!textSetKerning(t, 1, 3, true, -80.0f)) return false;
    const auto st = t.characterStyles();
    if (st[0].kerningOff || !st[1].kerningOff || st[1].kern != -80.0f || !st[2].kerningOff || st[3].kerningOff) return false;
    if (!textSetKerning(t, 1, 3, false, 0.0f)) return false;
    if (t.characterStyles()[1].kerningOff) return false;

    Text smooth = t; smooth.antiAlias = TextAntiAlias::Smooth;
    Text none = t; none.antiAlias = TextAntiAlias::None;
    Text strong = t; strong.antiAlias = TextAntiAlias::Strong;
    std::vector<float> cSmooth, cNone, cStrong; float b1[4], b2[4], b3[4];
    if (!textCoverage(smooth, 240, 100, cSmooth, b1) || !textCoverage(none, 240, 100, cNone, b2) || !textCoverage(strong, 240, 100, cStrong, b3)) return false;
    for (float v : cNone) if (v != 0.0f && v != 1.0f) return false;
    float sSmooth = 0, sStrong = 0;
    for (float v : cSmooth) sSmooth += v;
    for (float v : cStrong) sStrong += v;
    if (!(sStrong > sSmooth)) return false;

    Text decoded;
    if (!decoded.load(none.save()) || decoded.antiAlias != TextAntiAlias::None) return false;
    return true;
}

// Independent perimeter oracle for the 200x100 rectangle at (20,20) used by PhotoCraft's closed-path hit tests.
static std::pair<float, float> closedRectOracle(float s) {
    s = std::fmod(s, 600.0f);
    if (s < 0.0f) s += 600.0f;
    if (s < 200.0f) return {20.0f + s, 20.0f};
    if (s < 300.0f) return {220.0f, 20.0f + (s - 200.0f)};
    if (s < 500.0f) return {220.0f - (s - 300.0f), 120.0f};
    return {20.0f, 120.0f - (s - 500.0f)};
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs closed_path_forward_hit_after_last_caret,
// closed_path_backward_hit_before_first_caret): forward/backward hits just outside text endpoints clamp to 0 / end.
static bool closedPathForwardAndBackwardHitNearEndpoints() {
    const BezierPath rect = areaPolyPath({{20, 20}, {220, 20}, {220, 120}, {20, 120}});
    for (int align : {0, 1, 2}) {
        Text t; t.size = 24; t.align = align; t.pathText = true; t.path = rect; t.pathStart = 575.0f;
        t.str = "ssssssssssss";
        TextLayoutInfo l;
        if (!textLayout(t, l, 72.0f) || l.lines.empty()) return false;
        float x0 = 0, xEnd = 0, top = 0, bot = 0;
        l.caret(0, x0, top, bot);
        l.caret(t.str.size(), xEnd, top, bot);
        const auto fwd = closedRectOracle(575.0f + (xEnd - t.x) + 2.0f);
        if (typePathOffsetAt(t, fwd.first, fwd.second, 72.0f) != t.str.size()) return false;
        const auto bwd = closedRectOracle(575.0f + (x0 - t.x) - 2.0f);
        if (typePathOffsetAt(t, bwd.first, bwd.second, 72.0f) != 0) return false;
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs open_path_hits_keep_endpoint_clamping)
static bool openPathHitsKeepEndpointClamping() {
    Subpath sp; sp.closed = false;
    sp.knots.push_back({20, 100, 20, 100, 20, 100});
    sp.knots.push_back({380, 100, 380, 100, 380, 100});
    Text t; t.size = 24; t.pathText = true; t.path = {sp}; t.pathStart = 180.0f; t.str = "ssss";
    if (typePathOffsetAt(t, 198.0f, 100.0f, 72.0f) != 0) return false;
    if (typePathOffsetAt(t, 20.0f, 100.0f, 72.0f) != 0) return false;
    if (typePathOffsetAt(t, 380.0f, 100.0f, 72.0f) != 4) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs closed_path_upstream_caret_rectangle_left_edge_roundtrip):
// caret coordinates across the closed rectangle seam (start=575, perimeter=600) round-trip to exact byte indices.
static bool closedPathUpstreamCaretSeamRoundtrip() {
    Text t; t.size = 24; t.pathText = true; t.path = areaPolyPath({{20, 20}, {220, 20}, {220, 120}, {20, 120}});
    t.pathStart = 575.0f; t.str = "ssssssssssss";
    TextLayoutInfo l;
    if (!textLayout(t, l, 72.0f)) return false;
    bool crossedSeam = false;
    for (size_t idx : {size_t(1), size_t(4), size_t(7), size_t(10)}) {
        float cx = 0, top = 0, bot = 0;
        l.caret(idx, cx, top, bot);
        const float dist = t.pathStart + (cx - t.x);
        if (dist > 600.0f) crossedSeam = true;
        const auto pt = closedRectOracle(dist);
        if (typePathOffsetAt(t, pt.first, pt.second, 72.0f) != idx) return false;
    }
    return crossedSeam;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs caret_hits_type_on_a_path_along_the_curve):
// vertical path text places caret hits along the curve rather than a straight horizontal line.
static bool caretHitsTypeOnPathAlongCurve() {
    Subpath sp; sp.closed = false;
    sp.knots.push_back({300, 10, 300, 10, 300, 10});
    sp.knots.push_back({300, 195, 300, 195, 300, 195});
    Text t; t.size = 24; t.pathText = true; t.path = {sp}; t.pathStart = 10.0f; t.str = "ABCDEFGH";
    if (typePathOffsetAt(t, 300.0f, 18.0f, 72.0f) != 0) return false;
    const size_t mid = typePathOffsetAt(t, 296.0f, 60.0f, 72.0f);
    const size_t farPt = typePathOffsetAt(t, 296.0f, 190.0f, 72.0f);
    return mid > 0 && mid < farPt;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs effective_range_safeguards_reject_malformed_and_inverted_ranges)
static bool typePathEffectiveRangeRejectsMalformedAndInverted() {
    float s = 0, e = 0;
    auto mk = [](float start, float end) { Text t; t.pathText = true; t.pathStart = start; t.pathEnd = end; return t; };
    if (typePathEffectiveRange(mk(50.0f, 20.0f), 100.0f, false, s, e)) return false;
    if (typePathEffectiveRange(mk(-5.0f, 50.0f), 100.0f, false, s, e)) return false;
    if (typePathEffectiveRange(mk(-5.0f, -1.0f), 100.0f, false, s, e)) return false;
    const float nanV = std::numeric_limits<float>::quiet_NaN();
    const float infV = std::numeric_limits<float>::infinity();
    if (typePathEffectiveRange(mk(nanV, 50.0f), 100.0f, false, s, e)) return false;
    if (typePathEffectiveRange(mk(10.0f, nanV), 100.0f, false, s, e)) return false;
    if (typePathEffectiveRange(mk(10.0f, infV), 100.0f, false, s, e)) return false;
    if (!typePathEffectiveRange(mk(20.0f, 80.0f), 100.0f, false, s, e) || s != 20.0f || e != 80.0f) return false;
    if (!typePathEffectiveRange(mk(80.0f, 140.0f), 100.0f, true, s, e) || std::fabs(s - 80.0f) > 1e-4f || std::fabs(e - 140.0f) > 1e-4f) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs crossing_the_path_flips_and_remaps_the_interval,
// shortened_path_stale_explicit_end_*, shortened_path_start_beyond_new_length_*):
// flipping remaps symmetrically across the path length and shortened paths clamp stale ranges safely.
static bool typePathFlipRemapsIntervalAndClampsShortenedPath() {
    float ns = 0, ne = 0;
    if (!typePathFlipRemap(10.0f, 40.0f, 100.0f, false, ns, ne)) return false;
    if (std::fabs(ns - 60.0f) > 1e-4f || std::fabs(ne - 90.0f) > 1e-4f) return false;
    // Flipping back recovers the original [10, 40].
    float rs = 0, re = 0;
    if (!typePathFlipRemap(ns, ne, 100.0f, false, rs, re)) return false;
    if (std::fabs(rs - 10.0f) > 1e-4f || std::fabs(re - 40.0f) > 1e-4f) return false;
    // Shortened path: stale explicit end (80 on new length 50) and start beyond length (70 on 50) clamp safely.
    Text staleEnd; staleEnd.pathText = true; staleEnd.pathStart = 10.0f; staleEnd.pathEnd = 80.0f;
    if (!typePathEffectiveRange(staleEnd, 50.0f, false, ns, ne) || ns != 10.0f || ne != 50.0f) return false;
    Text staleStart; staleStart.pathText = true; staleStart.pathStart = 70.0f; staleStart.pathEnd = 90.0f;
    if (!typePathEffectiveRange(staleStart, 50.0f, false, ns, ne) || ns != 50.0f || ne != 50.0f) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_transform.rs frame, MOVE_REACH_PT = 38.0):
// 35 pt outside the text frame stays in move reach; 40 pt outside does not; rotated/empty frames stay finite >= 1 px.
static bool typeTransformFrameAndMoveReachMatchPhotoCraft() {
    Text box; box.x = 100; box.y = 100; box.boxWidth = 200; box.boxHeight = 80; box.str = "Hello";
    float q[8] = {};
    if (!typeTransformFrameQuad(box, q, 72.0f)) return false;
    if (std::fabs(q[0] - 100.0f) > 1e-3f || std::fabs(q[4] - 300.0f) > 1e-3f || std::fabs(q[5] - 180.0f) > 1e-3f) return false;
    if (!typeMoveWithinReach(box, 335.0f, 140.0f, 1.0f, 72.0f)) return false;
    if (typeMoveWithinReach(box, 340.0f, 140.0f, 1.0f, 72.0f)) return false;
    // Zoom scales screen-point distance: 20 doc px at 200% zoom = 40 screen pt -> outside reach!
    if (typeMoveWithinReach(box, 320.0f, 140.0f, 2.0f, 72.0f)) return false;
    // Empty point text still produces a valid >= 1x1 frame.
    Text empty; empty.x = 50; empty.y = 60; empty.size = 24; empty.str = "";
    if (!typeTransformFrameQuad(empty, q, 72.0f) || !(q[2] - q[0] >= 1.0f && q[5] - q[1] >= 1.0f)) return false;
    // Area type frame uses the closed path's bounds mapped by layer rotation.
    Text area; area.x = 50; area.y = 50; area.rotation = 90.0f; area.areaText = true;
    area.path = areaPolyPath({{0, 0}, {100, 0}, {100, 40}, {0, 40}});
    if (!typeTransformFrameQuad(area, q, 72.0f)) return false;
    // (100, 0) rotated 90 deg around (50, 50) maps to (50, 150).
    return std::fabs(q[2] - 50.0f) < 1e-2f && std::fabs(q[3] - 150.0f) < 1e-2f;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ctrl_period_cancel_tests.rs):
// Esc and Cmd/Ctrl+. cancel editing unless Shift/Alt is held or an IME composition is active.
static bool typeCancelShortcutFollowsCtrlPeriodAndImeRules() {
    if (!typeCancelShortcut(true, false, false, false, false, false)) return false;
    if (!typeCancelShortcut(false, true, true, false, false, false)) return false;
    if (typeCancelShortcut(false, true, true, true, false, false)) return false;   // Shift+Cmd+. grows font size
    if (typeCancelShortcut(false, true, false, false, false, false)) return false; // plain '.' types a period
    if (typeCancelShortcut(false, true, true, false, false, true)) return false;   // IME composing keeps session
    if (typeCancelShortcut(true, false, false, false, false, true)) return false;  // Esc while IME composing keeps session
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs dragging_a_box_handle_resizes_the_paragraph_box,
// type_box_preview.rs a_width_drag_rewraps_the_preview_and_ends_as_the_sync_drag):
// resizing a paragraph box rewraps lines cleanly and matches synchronous layout.
static bool typeParagraphBoxResizeRewrapsLines() {
    Text t; t.x = 20; t.y = 20; t.size = 24; t.boxWidth = 320; t.boxHeight = 160;
    t.str = "The quick brown fox jumps over the lazy dog";
    TextLayoutInfo wide, narrow;
    if (!textLayout(t, wide, 72.0f)) return false;
    t.boxWidth = 110.0f;
    if (!textLayout(t, narrow, 72.0f)) return false;
    if (!(narrow.lines.size() > wide.lines.size())) return false;
    for (const auto& ln : narrow.lines) if (ln.x1 - ln.x0 > 130.0f) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/locked_layer_alert_tests.rs):
// locked group locks its descendant text layer while unlocked layers remain editable.
static bool typeLockedLayerAndGroupPreventEditing() {
    Doc d = newDoc(300, 200, false);
    Text t; t.x = 40; t.y = 40; t.size = 28; t.str = "Locked";
    Fill f; f.kind = FILL_SOLID;
    addTextLayer(d, t, f);
    const int textIdx = d.active;
    if (groupLocked(d, d.layers[textIdx].groupId)) return false;
    if (!groupLayers(d, {textIdx})) return false;
    d.groups.back().locked = true;
    if (!groupLocked(d, d.layers[textIdx].groupId)) return false;
    if (groupLocked(d, 0)) return false; // unlocked canvas / root layer still editable
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/size_presets_tests.rs
// the_list_follows_the_type_units_in_pixels, the_list_follows_the_type_units_in_millimetres):
// presets convert cleanly to px at 144 ppi and to resolution-independent mm.
static bool typeSizePresetsFollowPixelAndMillimetreUnits() {
    const TextUnit px144 = textUnit(1, 144.0f);
    const TextUnit mm72 = textUnit(2, 72.0f);
    const TextUnit mm300 = textUnit(2, 300.0f);
    if (typePresetLabel(12.0f * px144.scale, px144.label) != "24 px") return false;
    if (typePresetLabel(12.0f * mm72.scale, mm72.label) != "4.23 mm") return false;
    if (typePresetLabel(12.0f * mm300.scale, mm300.label) != "4.23 mm") return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/tests.rs closed_path_aligned_selection_highlights_every_visible_cluster):
// centered and right-aligned text on a closed path produces negative text-space coordinates yet keeps every cluster visible.
static bool closedPathAlignedClustersStayVisible() {
    const BezierPath rect = areaPolyPath({{20, 20}, {220, 20}, {220, 120}, {20, 120}});
    for (int align : {1, 2}) {
        Text t; t.x = 0; t.y = 0; t.size = 24; t.align = align; t.pathText = true; t.path = rect;
        t.pathStart = 575.0f; t.str = "ssssssssssss";
        TextLayoutInfo l;
        if (!textLayout(t, l, 72.0f) || l.lines.empty()) return false;
        if (!(l.lines[0].x0 < 0.0f)) return false;
        if (l.clusters.size() != 12) return false;
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs alt_dragging_a_box_edge_mirrors_the_opposite_edge,
// alt_pressed_mid_drag_mirrors_about_the_press_centre, alt_mirrors_side_and_corner_drags_and_clamps_at_the_minimum):
// Alt-dragging a paragraph box mirrors symmetrically about the press-time centre and clamps at MIN_BOX = 4 px.
static bool typeAltBoxResizeMirrorsAndClampsAtMinimum() {
    float r[4] = {};
    // Right edge (handle 5) of [100, 50, 200, 100] (centre = 200, 100): drag to x=340 (+40) with Alt -> [60, 50, 280, 100].
    typeResizeBox(100, 50, 200, 100, 5, 340, 100, true, r);
    if (std::fabs(r[0] - 60.0f) > 1e-4f || std::fabs(r[2] - 280.0f) > 1e-4f || std::fabs(r[3] - 100.0f) > 1e-4f) return false;
    // Releasing Alt mid-drag recomputes from press-time snapshot -> left edge returns to 100, width becomes 240.
    typeResizeBox(100, 50, 200, 100, 5, 340, 100, false, r);
    if (std::fabs(r[0] - 100.0f) > 1e-4f || std::fabs(r[2] - 240.0f) > 1e-4f) return false;
    // Corner drag (handle 0 = top-left) dragged PAST press centre (200, 100) to (250, 150) with Alt clamps to MIN_BOX = 4 around centre!
    typeResizeBox(100, 50, 200, 100, 0, 250, 150, true, r);
    if (std::fabs(r[0] - 198.0f) > 1e-4f || std::fabs(r[1] - 98.0f) > 1e-4f ||
        std::fabs(r[2] - 4.0f) > 1e-4f || std::fabs(r[3] - 4.0f) > 1e-4f) return false;
    // Bottom-right corner (handle 2) dragged outward to (330, 170) with Alt mirrors both axes symmetrically.
    typeResizeBox(100, 50, 200, 100, 2, 330, 170, true, r);
    return std::fabs(r[0] - 70.0f) < 1e-4f && std::fabs(r[1] - 30.0f) < 1e-4f &&
           std::fabs(r[2] - 260.0f) < 1e-4f && std::fabs(r[3] - 140.0f) < 1e-4f;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs the_overflow_handle_flags_a_box_that_cannot_hold_its_text,
// the_whole_enlarged_overflow_handle_grabs_in_a_rotated_view, a_short_overflowing_box_keeps_its_middle_handles):
// paragraph box height clips overflowing lines, sets overflows(), enlarges handle 2 reach, yet keeps middle-handle priority.
static bool typeParagraphBoxOverflowClipsAndEnlargesHandle() {
    Text t; t.x = 20; t.y = 20; t.size = 24; t.boxWidth = 100; t.boxHeight = 35;
    t.str = "One two three four five six seven eight nine ten";
    TextLayoutInfo tight, roomy;
    if (!textLayout(t, tight, 72.0f) || !tight.overflows(t.str)) return false;
    t.boxHeight = 400;
    if (!textLayout(t, roomy, 72.0f) || roomy.overflows(t.str)) return false;
    // Enlarged overflow handle (corner 2 at (120, 55)) grabs 7 px away when overflowing (within 11/2*sqrt(2)=7.78),
    // but NOT when non-overflowing (ordinary reach = 6 px).
    Text shortBox = t; shortBox.boxHeight = 35;
    if (typeBoxHandleHit(shortBox, 127.0f, 62.0f, 1.0f, false) != -1) return false;
    if (typeBoxHandleHit(shortBox, 127.0f, 62.0f, 1.0f, true) != 2) return false;
    // Short overflowing box (height 14 px): middle-right handle 5 at (120, 27) is 7 px from corner 2
    // (inside corner 2's 7.78 px enlarged reach, outside 6 px ordinary reach), yet handle 5 still wins!
    shortBox.boxHeight = 14;
    if (typeBoxHandleHit(shortBox, 120.0f, 27.0f, 1.0f, true) != 5) return false;
    // Point text never overflows.
    Text pt; pt.x = 20; pt.y = 20; pt.size = 24; pt.str = "Hello";
    TextLayoutInfo ptLayout;
    if (!textLayout(pt, ptLayout, 72.0f) || ptLayout.overflows(pt.str)) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs a_one_anchor_work_path_is_not_a_path_target,
// paths_with_too_many_anchors_are_not_hover_targets, hidden_target_path_is_not_a_click_target, click_outside_paths_still_makes_point_text):
// path target rejects 1-anchor work paths, over-cap (>4096 knot) paths, hidden shape layers, and outside points.
static bool typePathTargetRejectsOneAnchorOverCapHiddenAndOutside() {
    // 1. One-anchor work path is not a path target.
    {
        Doc d = newDoc(200, 200, false);
        Subpath sp; sp.closed = false; sp.knots.push_back({80, 80, 80, 80, 80, 80});
        d.workPath = {sp};
        if (App::typePathTargetKind(d, 80, 80, false, 1.0f) != 0) return false;
    }
    // 2. Path exceeding AreaShape::MAX_KNOTS (4096) is not a hover/click target.
    {
        Doc d = newDoc(300, 300, false);
        Subpath sp; sp.closed = true;
        for (int i = 0; i < 4097; ++i) {
            const float a = (float)i * 6.2831853f / 4097.0f;
            const float x = 150.0f + 80.0f * std::cos(a), y = 150.0f + 80.0f * std::sin(a);
            sp.knots.push_back({x, y, x, y, x, y});
        }
        d.workPath = {sp};
        if (App::typePathTargetKind(d, 150, 150, false, 1.0f) != 0) return false;
        if (App::typePathTargetKind(d, 230, 150, false, 1.0f) != 0) return false;
    }
    // 3. Hidden shape layer is not a click target; visible shape layer hits area inside and none outside.
    {
        Doc d = newDoc(300, 300, false);
        Shape sh; sh.kind = SHAPE_RECT; sh.x0 = 50; sh.y0 = 50; sh.x1 = 150; sh.y1 = 150;
        Fill f; f.kind = FILL_SOLID;
        addShapeLayer(d, sh, f);
        int shIdx = -1;
        if (App::typePathTargetKind(d, 100, 100, false, 1.0f, &shIdx) != 1 || shIdx != d.active) return false;
        if (App::typePathTargetKind(d, 50, 100, false, 1.0f) != 2) return false;
        if (App::typePathTargetKind(d, 50, 100, true, 1.0f) != 1) return false; // vertical skips OnPath, still inside/area or none
        if (App::typePathTargetKind(d, 250, 250, false, 1.0f) != 0) return false; // outside makes point text
        d.layers[d.active].visible = false;
        if (App::typePathTargetKind(d, 100, 100, false, 1.0f) != 0) return false;
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs body_drag_can_move_text_when_range_reaches_the_open_endpoint):
// open path body drag keeps the aligned anchor clamped inside [0, length] for left, centre, and right alignment.
static bool typePathMovedOpenRangeClampsEndpointsByAlignment() {
    float outEnd = 0;
    // Left-aligned [20, 60] on length 100 dragged +60 -> anchor clamps at 80? Wait: anchor = clamp(20+60=80), end = min(80+40, 100) = 100.
    const float sL = typePathMovedOpenRange(20, 60, 60, 0.0f, 100, outEnd);
    if (std::fabs(sL - 80.0f) > 1e-4f || std::fabs(outEnd - 100.0f) > 1e-4f) return false;
    // Left-aligned dragged past length (+120) clamps anchor at 100, end at 100.
    const float sL2 = typePathMovedOpenRange(20, 60, 120, 0.0f, 100, outEnd);
    if (std::fabs(sL2 - 100.0f) > 1e-4f || std::fabs(outEnd - 100.0f) > 1e-4f) return false;
    // Right-aligned [40, 80] dragged -60 -> anchor = clamp(80-60=20), start = max(20-40, 0) = 0, end = 20.
    const float sR = typePathMovedOpenRange(40, 80, -60, 1.0f, 100, outEnd);
    if (std::fabs(sR - 0.0f) > 1e-4f || std::fabs(outEnd - 20.0f) > 1e-4f) return false;
    // Center-aligned [30, 70] (center 50, half 20) dragged +40 -> center 90, half = min(20, 90, 10) = 10 -> [80, 100].
    const float sC = typePathMovedOpenRange(30, 70, 40, 0.5f, 100, outEnd);
    return std::fabs(sC - 80.0f) < 1e-4f && std::fabs(outEnd - 100.0f) < 1e-4f;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_tests.rs external_edit_invalidates_the_preedit_and_rejects_its_late_commit,
// reversed_selection_keeps_its_direction_in_byte_offsets, delete_surrounding_bytes_with_preedit_excludes_the_composition,
// an_empty_point_text_reports_an_available_empty_snapshot):
static bool typeImeExternalEditAndReversedSelectionAndEmptySnapshot() {
    // 1. Empty text reports an available zero-byte snapshot.
    {
        TypeImeState ed; TypeImeOffsets off;
        if (!typeImeOffsets("", ed, off) || off.cursorByte != 0 || off.anchorByte != 0 || off.hasPreedit) return false;
    }
    // 2. Reversed selection over multi-byte UTF-8 preserves anchorByte > cursorByte.
    {
        const std::string utf8 = "a\xC3\xA9" "b"; // "aéb" (4 bytes: 0, 1..3, 3..4)
        TypeImeState ed; ed.anchor = 2; ed.caret = 1;
        TypeImeOffsets off;
        if (!typeImeOffsets(utf8, ed, off) || off.anchorByte != 3 || off.cursorByte != 1) return false;
    }
    // 3. External edit invalidates preedit so typeImePreeditIsCurrent rejects stale range and reconcile clears it.
    {
        Text t; t.str = "Hello";
        TypeImeState ed; ed.caret = ed.anchor = 5;
        if (!typeImeUpdate(t, ed, "\xE3\x81\x82", false) || !ed.hasPreedit) return false;
        t.str = "External"; // external edit replaced the text behind IME's back
        TypeImeOffsets off;
        if (!typeImeOffsets(t.str, ed, off)) return false;
        if (typeImePreeditIsCurrent(t.str, ed, off)) return false;
        if (!typeImeReconcilePreedit(t.str, ed) || ed.hasPreedit) return false;
    }
    // 4. Delete surrounding bytes with active preedit excludes the composition itself.
    {
        Text t; t.str = "abCD";
        TypeImeState ed; ed.caret = ed.anchor = 2;
        if (!typeImeUpdate(t, ed, "xy", false) || t.str != "abxyCD") return false;
        // Delete 1 byte before preedit ('b') and 1 byte after preedit ('C'): composition "xy" stays intact -> "axyD".
        if (!typeImeDeleteBytes(t, ed, 1, 1) || t.str != "axyD" || !ed.hasPreedit || ed.preeditStart != 1 || ed.preeditLen != 2) return false;
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/mask_escape_tests.rs):
// Escape commits a non-empty Type Mask regardless of useEscToCommit; empty mask or active IME cancels.
static bool typeMaskEscapeAndPlaceholderRulesMatchPhotoCraft() {
    if (typeEscapeAction(true, false, false, false) != 1) return false;  // non-empty mask commits even with pref off
    if (typeEscapeAction(true, false, true, false) != 1) return false;   // non-empty mask commits with pref on
    if (typeEscapeAction(true, true, true, false) != 2) return false;    // empty mask cancels
    if (typeEscapeAction(true, false, true, true) != 2) return false;    // composing IME cancels mask
    if (typeEscapeAction(false, false, true, false) != 1) return false;  // normal Type commits when pref on
    if (typeEscapeAction(false, false, false, false) != 2) return false; // normal Type cancels when pref off
    if (typeEscapeAction(false, false, false, true) != 0) return false;  // normal Type ignores Esc while IME composing
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/canvas_tests.rs clicking_inside_a_shape_starts_area_type_in_one_step,
// clicking_on_a_path_outline_starts_type_on_the_path_where_clicked, the_path_pointer_is_off_while_dragging_a_text_box_or_editing,
// type_mask_tools_ignore_paths, over_existing_type_on_a_shape_the_pointer_is_the_plain_i_beam_and_a_click_edits_it):
// hover cursor selects Area inside a closed path, OnPath on its outline, and plain I-beam while editing,
// using Type Mask, dragging a text box, or hovering shown type (unless Shift is held).
static bool typeHoverCursorFollowsPhotoCraftRules() {
    Doc d = newDoc(300, 300, false);
    Shape sh; sh.kind = SHAPE_RECT; sh.x0 = 50; sh.y0 = 50; sh.x1 = 210; sh.y1 = 190;
    Fill f; f.kind = FILL_SOLID;
    addShapeLayer(d, sh, f);
    const int shapeIdx = d.active;
    // Inside closed shape -> Area (1); on outline -> OnPath (2); outside -> None (0).
    if (App::typeHoverPathTargetKind(d, 130, 120, false, false, false, false, 0, 0, 1.0f, false) != 1) return false;
    if (App::typeHoverPathTargetKind(d, 50, 120, false, false, false, false, 0, 0, 1.0f, false) != 2) return false;
    if (App::typeHoverPathTargetKind(d, 10, 10, false, false, false, false, 0, 0, 1.0f, false) != 0) return false;
    // Type Mask tools ignore paths (plain I-beam both inside and on outline).
    if (App::typeHoverPathTargetKind(d, 130, 120, false, true, false, false, 0, 0, 1.0f, false) != 0) return false;
    if (App::typeHoverPathTargetKind(d, 50, 120, false, true, false, false, 0, 0, 1.0f, false) != 0) return false;
    // Editing turns off the path pointer.
    if (App::typeHoverPathTargetKind(d, 130, 120, false, false, true, false, 0, 0, 1.0f, false) != 0) return false;
    // While button held: small drag (<4 px) keeps press-start target; box drag (>=4 px both ways) clears it.
    if (App::typeHoverPathTargetKind(d, 132, 122, false, false, false, true, 130, 120, 1.0f, false) != 1) return false;
    if (App::typeHoverPathTargetKind(d, 145, 135, false, false, false, true, 130, 120, 1.0f, false) != 0) return false;
    // Over an existing shown text layer sitting inside the shape: unshifted -> plain I-beam (0), Shift -> Area (1).
    Text t; t.x = 90; t.y = 100; t.size = 32; t.str = "Hello";
    addTextLayer(d, t, f);
    const int textIdx = d.active;
    d.active = shapeIdx; // keep shape layer active as the path source while text sits above it
    const float tx = (d.layers[textIdx].text.box[0] + d.layers[textIdx].text.box[2]) * 0.5f;
    const float ty = (d.layers[textIdx].text.box[1] + d.layers[textIdx].text.box[3]) * 0.5f;
    if (App::typeHoverPathTargetKind(d, tx, ty, false, false, false, false, 0, 0, 1.0f, false) != 0) return false;
    if (App::typeHoverPathTargetKind(d, tx, ty, false, false, false, false, 0, 0, 1.0f, true) != 1) return false;
    // Hiding the text layer lets the unshifted hover cursor see the shape's Area target again.
    d.layers[textIdx].visible = false;
    if (App::typeHoverPathTargetKind(d, tx, ty, false, false, false, false, 0, 0, 1.0f, false) != 1) return false;
    return true;
}


// ---- artboards, after PhotoCraft (crates/engine/src/cmd/artboard_cmds/tests.rs and ui-egui/src/tools/artboard_tool.rs)
static bool sameBoardRect(const Rect& a, const Rect& b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; }
static bool redAt(const Doc& d, int x, int y) {
    if (x < 0 || y < 0 || x >= d.w || y >= d.h) return false;
    Image out(d.w, d.h);
    composite(d, out, {x, y, x + 1, y + 1}, false);
    const uint8_t* p = out.at(x, y);
    return p[0] > 250 && p[1] < 5 && p[3] > 250;
}
static void paintRedSquare(Layer& l, int from, int to) {
    for (int y = from; y < to; ++y) for (int x = from; x < to; ++x) { uint8_t* p = l.img.at(x, y); p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255; }
}
// a 100 x 80 document; board "Board" at (10, 10)-(50, 50), transparent, holding a red square at (10..30)^2
static Doc boardWithSquare() {
    Doc d = newDoc(100, 80, false);
    const int b = newArtboard(d, {10, 10, 50, 50}, ARTBOARD_TRANSPARENT);
    d.artboards[b].name = "Board";
    for (LayerGroup& g : d.groups) if (g.id == d.artboards[b].groupId) g.name = "Board";
    Layer sq = emptyLayer(d, "Layer 1");
    paintRedSquare(sq, 10, 30);
    sq.groupId = d.artboards[b].groupId;
    d.layers.push_back(std::move(sq));
    return d;
}

// artboard_tool.rs: an edge handle resizes, an edge dragged past the opposite one flips the board (never under a
// pixel), and Shift on a corner keeps the proportions from the opposite corner
static bool artboardHandlesResizeFlipAndKeepProportions() {
    return sameBoardRect(artboardResized({20, 30, 120, 110}, 1, 0, 40, 5), {20, 30, 160, 110}) &&
           sameBoardRect(artboardResized({20, 30, 120, 110}, -1, 0, 150, 0), {120, 30, 170, 110}) &&
           sameBoardRect(artboardResized({20, 30, 120, 110}, -1, 0, 100, 0), {120, 30, 121, 110}) &&
           sameBoardRect(artboardResized({20, 30, 120, 110}, 0, -1, 7, -10), {20, 20, 120, 110}) &&
           sameBoardRect(artboardResizedKeep({20, 30, 120, 80}, 1, 1, 40, 5), {20, 30, 160, 100}) &&
           sameBoardRect(artboardResizedKeep({20, 30, 120, 80}, 1, 1, -150, 0), {-80, 30, 20, 80}) &&
           sameBoardRect(artboardResizedKeep({20, 30, 120, 80}, -1, -1, -10, 0), {10, 25, 120, 80});
}

// new_artboards_place_and_grow_canvas: numbered boards, the canvas grows right and down, and past the origin
// everything shifts; a board too big for the canvas is refused and changes nothing
static bool artboardsPlaceAndGrowTheCanvas() {
    Doc d = newDoc(100, 80, false);
    const int a = newArtboard(d, {0, 0, 100, 80}, ARTBOARD_WHITE);
    const int b = newArtboard(d, {200, 0, 300, 80}, ARTBOARD_BLACK);
    if (a != 0 || b != 1 || d.artboards[0].name != "Artboard 1" || d.artboards[1].name != "Artboard 2" || d.w != 300 || d.h != 80) return false;
    Image out(d.w, d.h);
    composite(d, out, {0, 0, d.w, d.h}, false);
    const bool painted = out.at(50, 40)[0] > 250 && out.at(50, 40)[3] > 250 && out.at(250, 40)[0] < 5 && out.at(250, 40)[3] > 250 && out.at(150, 40)[3] == 0;
    // the newest board is on top of the layer stack
    int topGroup = 0;
    for (const LayerTreeEntry& e : layerTreeWalk(d)) if (e.depth == 0) topGroup = e.group ? e.id : 0;
    const bool onTop = topGroup == d.artboards[1].groupId;
    const int c = newArtboard(d, {-50, -20, 0, 20}, ARTBOARD_WHITE);
    const bool shifted = c == 2 && d.w == 350 && d.h == 100 && sameBoardRect(d.artboards[0].rect, {50, 20, 150, 100}) &&
                         sameBoardRect(d.artboards[2].rect, {0, 0, 50, 40}) && d.artboards[2].name == "Artboard 3";
    const bool refused = newArtboard(d, {0, 0, ARTBOARD_MAX_SIDE + 1, 10}, ARTBOARD_WHITE) < 0 &&
                         newArtboard(d, {ARTBOARD_MAX_SIDE, 0, ARTBOARD_MAX_SIDE + 10, 10}, ARTBOARD_WHITE) < 0 && d.w == 350 && d.artboards.size() == 3;
    d.artboards[1].name = "Artboard 5";
    return painted && onTop && shifted && refused && nextArtboardName(d) == "Artboard 2";
}

// add_beside_places_a_board_on_each_side_and_alt_duplicates_contents (#3033)
static bool artboardPlusButtonsAddBesideAndAltDuplicates() {
    Doc d = boardWithSquare();
    const int right = addArtboardBeside(d, 0, ARTBOARD_RIGHT, false);
    if (right < 0 || !sameBoardRect(d.artboards[right].rect, {150, 10, 190, 50}) || redAt(d, 155, 15)) return false;
    const int below = addArtboardBeside(d, 0, ARTBOARD_BOTTOM, true);
    if (below < 0 || !sameBoardRect(d.artboards[below].rect, {10, 150, 50, 190}) || !redAt(d, 15, 155) || d.artboards[below].name != "Board copy") return false;
    // again on the right: that spot is taken, so the next free one
    const int again = addArtboardBeside(d, 0, ARTBOARD_RIGHT, false);
    if (again < 0 || !sameBoardRect(d.artboards[again].rect, {290, 10, 330, 50})) return false;
    // left of x = 10 is past the canvas origin: everything shifts right by 130 to make room
    const int before = d.w;
    const int left = addArtboardBeside(d, 0, ARTBOARD_LEFT, false);
    return left >= 0 && sameBoardRect(d.artboards[left].rect, {0, 10, 40, 50}) && sameBoardRect(d.artboards[0].rect, {140, 10, 180, 50}) &&
           redAt(d, 145, 15) && redAt(d, 145, 155) && d.w == before + 130 && addArtboardBeside(d, 0, 7, false) < 0;
}

// moving_an_artboard_past_the_canvas_grows_it, moving_an_artboard_left_of_or_above_the_origin_grows_the_canvas_there
static bool artboardMovesGrowTheCanvasEveryWay() {
    Doc d = boardWithSquare();
    if (!setArtboardRect(d, 0, {210, 70, 250, 110}, true) || d.w != 250 || d.h != 110 || !redAt(d, 215, 75) || redAt(d, 15, 15)) return false;
    Doc e = boardWithSquare();
    const int other = newArtboard(e, {60, 10, 90, 40}, ARTBOARD_WHITE);
    e.samplers.push_back({70, 20, ""});
    if (!setArtboardRect(e, 0, {-50, -20, -10, 20}, true)) return false;
    return sameBoardRect(e.artboards[0].rect, {0, 0, 40, 40}) && sameBoardRect(e.artboards[other].rect, {110, 30, 140, 60}) &&
           e.w == 150 && e.h == 100 && e.samplers[0].x == 120 && e.samplers[0].y == 40 &&
           redAt(e, 0, 0) && redAt(e, 19, 19) && !redAt(e, 20, 20);
}

// resizing leaves the contents where they are (Photoshop); the background follows the board; a shape on a board
// moved partly past the edge comes along whole (#2389)
static bool artboardResizeKeepsContentsAndShapesStayWhole() {
    Doc d = newDoc(100, 80, false);
    newArtboard(d, {10, 10, 50, 50}, ARTBOARD_WHITE);
    Layer sq = emptyLayer(d, "Layer 1");
    paintRedSquare(sq, 10, 30);
    sq.groupId = d.artboards[0].groupId;
    d.layers.push_back(std::move(sq));
    if (!setArtboardRect(d, 0, {10, 10, 80, 50}, false) || !redAt(d, 15, 15)) return false;
    Image out(d.w, d.h);
    composite(d, out, {0, 0, d.w, d.h}, false);
    const bool background = out.at(70, 20)[0] > 250 && out.at(70, 20)[1] > 250 && out.at(70, 20)[3] > 250 && out.at(85, 20)[3] == 0;
    // a red rectangle shape on the board, moved with it to x = 90: the canvas grows and the whole shape comes along
    Doc s = newDoc(100, 100, false);
    newArtboard(s, {10, 10, 50, 50}, ARTBOARD_TRANSPARENT);
    Layer shape = emptyLayer(s, "Rectangle 1");
    shape.fill.kind = FILL_SOLID; shape.fill.colour[0] = 1; shape.fill.colour[1] = shape.fill.colour[2] = 0;
    shape.shape.kind = SHAPE_RECT; shape.shape.x0 = 10; shape.shape.y0 = 20; shape.shape.x1 = 30; shape.shape.y1 = 30;
    shape.groupId = s.artboards[0].groupId;
    renderFill(s, shape);
    s.layers.push_back(std::move(shape));
    if (!setArtboardRect(s, 0, {90, 10, 130, 50}, true)) return false;
    return background && s.w == 130 && redAt(s, 91, 21) && redAt(s, 109, 29) && !redAt(s, 15, 25) && !redAt(s, 111, 25);
}

// a duplicated board brings nested groups along in the same order, as independent copies
static bool artboardDuplicateCopiesNestedGroups() {
    Doc d = boardWithSquare();
    const int last = (int)d.layers.size() - 1;
    if (!groupLayers(d, {last})) return false;
    const int inner = d.layers[last].groupId;
    const size_t groups = d.groups.size(), layers = d.layers.size();
    const int copy = addArtboardBeside(d, 0, ARTBOARD_RIGHT, true);
    if (copy < 0 || d.groups.size() != groups + 2 || d.layers.size() != layers + 2) return false;
    const int copyGroup = d.artboards[copy].groupId;
    int copiedInner = 0;
    for (const LayerGroup& g : d.groups) if (g.parentId == copyGroup) copiedInner = g.id;
    const Layer& copiedSquare = d.layers.back();
    if (!copiedInner || copiedInner == inner || copiedSquare.groupId != copiedInner || copiedSquare.x != 140) return false;
    // the copy's paint doesn't touch the original
    d.layers.back().img.at(10, 10)[1] = 255;
    const bool independent = d.layers[last].img.at(10, 10)[1] == 0;
    // the same tree shape twice: board > background, group > square
    int depthTwo = 0;
    for (const LayerTreeEntry& e : layerTreeWalk(d)) if (e.depth == 2) ++depthTwo;
    return independent && depthTwo == 2 && redAt(d, 155, 25) && redAt(d, 15, 25) &&
           artboardOfLayer(d, (int)d.layers.size() - 1) == copy && artboardOfLayer(d, last) == 0;
}

// a grown canvas keeps the selection, slices, marks, the ruler and the layers on their pixels
static bool artboardGrowCanvasKeepsEverythingAligned() {
    Doc d = newDoc(100, 80, false);
    d.sel.assign((size_t)d.w * d.h, 0);
    d.sel[(size_t)20 * d.w + 30] = 255;
    Slice slice; slice.rect = {5, 6, 25, 26}; d.slices.push_back(slice);
    d.counts.push_back({40, 50, ""});
    d.hasRuler = true; d.ruler[0] = 1; d.ruler[1] = 2; d.ruler[2] = 3; d.ruler[3] = 4;
    Layer l = emptyLayer(d, "Layer 1"); l.x = 3; d.layers.push_back(std::move(l));
    if (growCanvas(d, 90, 80, 0, 0) || growCanvas(d, 120, 90, 25, 0)) return false;   // smaller, or it doesn't fit
    if (!growCanvas(d, 150, 100, 30, 10)) return false;
    return d.w == 150 && d.h == 100 && d.sel.size() == (size_t)150 * 100 && d.sel[(size_t)30 * 150 + 60] == 255 && d.sel[(size_t)20 * 150 + 30] == 0 &&
           sameBoardRect(d.slices[0].rect, {35, 16, 55, 36}) && d.counts[0].x == 70 && d.counts[0].y == 60 &&
           d.ruler[0] == 31 && d.ruler[3] == 14 && d.layers.back().x == 33 && d.layers.back().y == 10;
}

// ---- Blend If, after PhotoCraft (crates/doc/src/blend_if.rs tests and crates/compose/src/tests.rs blend_if_*)
static void setRange(uint8_t r[4], int bl, int bh, int wl, int wh) { r[0] = (uint8_t)bl; r[1] = (uint8_t)bh; r[2] = (uint8_t)wl; r[3] = (uint8_t)wh; }
static bool blendIfRangesWeighAsPhotoshop() {
    uint8_t full[4], hard[4], split[4];
    setRange(full, 0, 0, 255, 255); setRange(hard, 50, 50, 200, 200); setRange(split, 0, 100, 155, 255);
    for (float v : {0.0f, 0.5f, 127.0f, 254.9f, 255.0f}) if (blendIfRangeWeight(full, v) != 1) return false;
    // full_range_shows_everything, unsplit_points_are_hard_thresholds, split_points_ramp_linearly
    if (blendIfRangeWeight(hard, 49) != 0 || blendIfRangeWeight(hard, 49.9f) != 0 || blendIfRangeWeight(hard, 50) != 1 ||
        blendIfRangeWeight(hard, 200) != 1 || blendIfRangeWeight(hard, 200.1f) != 0) return false;
    if (blendIfRangeWeight(split, 0) != 0 || std::fabs(blendIfRangeWeight(split, 50) - 0.5f) > 1e-6f || blendIfRangeWeight(split, 100) != 1 ||
        blendIfRangeWeight(split, 155) != 1 || std::fabs(blendIfRangeWeight(split, 205) - 0.5f) > 1e-6f || blendIfRangeWeight(split, 255) != 0) return false;
    // #9522: Gray is (30 R + 59 G + 11 B) / 100 rounded half down on whole levels
    if (blendIfGray(255, 0, 0) != 76 || blendIfGray(123, 126, 151) != 128 || blendIfGray(120, 129, 149) != 128) return false;
    // a level-20 value a few millionths off still counts as 20
    return blendIfLevel(20.0f / 255.0f - 1e-7f) == 20;
}
static Layer solidLayer(const Doc& d, const char* name, Rect r, float red, float green, float blue) {
    Layer l = emptyLayer(d, name);
    for (int y = r.y0; y < r.y1; ++y) for (int x = r.x0; x < r.x1; ++x) {
        uint8_t* p = l.img.at(x, y); p[0] = (uint8_t)std::lround(red * 255); p[1] = (uint8_t)std::lround(green * 255); p[2] = (uint8_t)std::lround(blue * 255); p[3] = 255;
    }
    return l;
}
static bool blendIfHidesByThisAndUnderlying() {
    // blend_if_this_layer_hides_by_the_layers_own_value: mid grey under a layer black left, white right
    Doc d = newDoc(8, 8, true);
    d.layers.push_back(solidLayer(d, "grey", {0, 0, 8, 8}, 0.5f, 0.5f, 0.5f));
    Layer bw = solidLayer(d, "bw", {0, 0, 4, 8}, 0, 0, 0);
    for (int y = 0; y < 8; ++y) for (int x = 4; x < 8; ++x) { uint8_t* p = bw.img.at(x, y); p[0] = p[1] = p[2] = 255; p[3] = 255; }
    setRange(bw.blendIf[0][0], 50, 50, 255, 255);   // Gray > This Layer: black point at 50 hides the blacks
    d.layers.push_back(bw);
    Image out;
    composite(d, out, {0, 0, 8, 8}, false);
    if (std::abs(out.at(1, 1)[0] - 128) > 1 || out.at(6, 1)[0] != 255) return false;
    setRange(d.layers.back().blendIf[0][0], 50, 50, 200, 200);   // white point at 200 hides the whites too
    composite(d, out, {0, 0, 8, 8}, false);
    if (std::abs(out.at(6, 1)[0] - 128) > 1) return false;
    setRange(d.layers.back().blendIf[0][0], 0, 0, 255, 255);
    if (!d.layers.back().blendIfDefault()) return false;
    composite(d, out, {0, 0, 8, 8}, false);
    if (out.at(1, 1)[0] != 0) return false;
    // blend_if_underlying_layer_hides_by_the_backdrop_value: red only over the darks (white point at 128 Underlying)
    Doc e = newDoc(8, 8, true);
    e.layers.push_back(solidLayer(e, "black", {0, 0, 4, 8}, 0, 0, 0));
    Layer red = solidLayer(e, "red", {0, 0, 8, 8}, 1, 0, 0);
    setRange(red.blendIf[0][1], 0, 0, 128, 128);
    e.layers.push_back(red);
    composite(e, out, {0, 0, 8, 8}, false);
    if (!(out.at(1, 1)[0] == 255 && out.at(1, 1)[1] == 0) || !(out.at(6, 1)[0] == 255 && out.at(6, 1)[1] == 255)) return false;
    // blend_if_hard_point_includes_its_own_level (over a part-transparent backdrop too)
    for (int k = 0; k <= 255; k += 17) {
        Doc f = newDoc(2, 1, false);
        Layer under = solidLayer(f, "under", {0, 0, 2, 1}, k / 255.0f, k / 255.0f, k / 255.0f);
        for (int x = 0; x < 2; ++x) under.img.at(x, 0)[3] = 184;
        f.layers.push_back(under);
        Layer top = solidLayer(f, "top", {0, 0, 2, 1}, 1, 0, 0);
        setRange(top.blendIf[1][1], k, k, 255, 255);
        f.layers.push_back(top);
        composite(f, out, {0, 0, 2, 1}, false);
        if (!(out.at(0, 0)[0] == 255 && out.at(0, 0)[1] == 0 && out.at(0, 0)[3] == 255)) return false;
    }
    // saved and read back
    std::string err;
    const std::string path = (std::filesystem::temp_directory_path() / "chimera-blendif.chimera").u8string();
    Doc back;
    if (!saveProject(e, path, err) || !openDoc(path, back, err)) return false;
    std::filesystem::remove(std::filesystem::u8path(path));
    return memcmp(back.layers.back().blendIf, e.layers.back().blendIf, 32) == 0 && back.layers.front().blendIfDefault();
}

// ---- Color Lookup, after PhotoCraft (crates/cms/src/lutfile.rs tests, compose adjust/color.rs lut3d_sample)
// an identity .3dl of edge n (12-bit nodes, blue fastest) under a shaper row
static std::string identity3dl(const std::vector<unsigned>& shaper, int n) {
    std::string t;
    for (size_t i = 0; i < shaper.size(); ++i) t += (i ? " " : "") + std::to_string(shaper[i]);
    t += "\n";
    auto node = [&](int i) { return std::to_string(i * 4095 / (n - 1)); };
    for (int r = 0; r < n; ++r) for (int g = 0; g < n; ++g) for (int b = 0; b < n; ++b) t += node(r) + " " + node(g) + " " + node(b) + "\n";
    return t;
}
static float lutGrey(const LutFile& l) { const float in[3] = {128.0f / 255, 128.0f / 255, 128.0f / 255}; float o[3]; lutSample(l, in, o); return std::round(o[0] * 255); }
static bool lutThreeDlShapersMatchPhotoshop() {
    LutFile l; std::string err;
    // three_dl_shaper_applies_before_the_table (#8982): grey 128 through 0 114 455 1023 gives 71; a squared shaper 64
    if (!parse3dl(identity3dl({0, 114, 455, 1023}, 4), l, err) || lutGrey(l) != 71) return false;
    const LutFile bent = l;
    std::vector<unsigned> squared;
    for (int i = 0; i < 17; ++i) squared.push_back((unsigned)std::lround(1023.0 * std::pow(i / 16.0, 2)));
    if (!parse3dl(identity3dl(squared, 17), l, err) || lutGrey(l) != 64) return false;
    if (!parse3dl(identity3dl({0, 341, 682, 1023}, 4), l, err) || lutGrey(l) != 128) return false;
    // the ends stay put, each channel bent on its own
    const float ends[3] = {0, 1, 0}, mid[3] = {1.0f / 3, 0, 2.0f / 3};
    float o[3];
    lutSample(bent, ends, o);
    if (o[0] != 0 || o[1] != 1 || o[2] != 0) return false;
    lutSample(bent, mid, o);
    if (std::fabs(o[0] - 114.0f / 1023) > 1e-4f || std::fabs(o[2] - 455.0f / 1023) > 1e-4f) return false;
    // a shaper finer than the table keeps its curve; a two-point shaper is applied, not dropped
    if (!parse3dl(identity3dl({0, 0, 512, 1023}, 2), l, err) || lutGrey(l) != 65) return false;
    if (!parse3dl(identity3dl({0, 512}, 2), l, err)) return false;
    const float top[3] = {1, 1, 1};
    lutSample(l, top, o);
    if (std::fabs(o[0] - 512.0f / 1023) > 1e-4f) return false;
    // knots survive a table that doesn't line up with them (5^3 and 17^3)
    for (int n : {5, 17}) {
        if (!parse3dl(identity3dl({0, 0, 512, 1023}, n), l, err)) return false;
        const float third[3] = {1.0f / 3, 0, 0};
        lutSample(l, third, o);
        if (std::fabs(o[0]) > 1e-6f) return false;
    }
    // refused: non-finite shapers, a junk token, two shaper rows, a shaper too fine to keep
    std::string body = identity3dl({0, 1, 2, 3}, 4);
    body = body.substr(body.find('\n') + 1);
    for (const char* bad : {"0 NaN 682 1023", "0 341 inf 1023", "NaN 341 682 1023", "0oops 114 455 1023", "0 341 junk 682 1023"})
        if (parse3dl(std::string(bad) + "\n" + body, l, err)) return false;
    if (parse3dl("0 114 455 1023\n0 114 455 1023\n" + body, l, err) || !parse3dl("0 114 455 1023\n" + body, l, err)) return false;
    std::vector<unsigned> fine;
    for (unsigned i = 0; i < 257; ++i) fine.push_back(std::min(i * 1023 / 256 + (i % 2 ? 40u : 0u), 1023u));
    if (parse3dl(identity3dl(fine, 2), l, err)) return false;
    // the 3DMESH / Title preamble still reads
    if (!parse3dl("3DMESH\nTitle lut 12\n" + identity3dl({0, 114, 455, 1023}, 4), l, err) || lutGrey(l) != 71) return false;
    // a float shaper is held to a float ramp: 0 0.1 0.3 1.0 gives grey 51
    return parse3dl("0 0.1 0.3 1.0\n" + body, l, err) && lutGrey(l) == 51;
}
static bool lutCubeLookAndSampling() {
    LutFile l; std::string err;
    // cube_title_with_hash_round_trips
    const std::string rows = "0 0 0 # x\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
    if (!parseCube("TITLE \"A #b\" # note\nLUT_3D_SIZE 2 # c\n# comment\n" + rows, l, err) || l.title != "A #b") return false;
    LutFile named = lutIdentity(2); named.title = "Look #3";
    if (!parseCube(writeCube(named), l, err) || l.title != "Look #3") return false;
    // a non-default domain round-trips through writeCube; a 1D cube becomes 33^3; bad files are refused
    LutFile dom = lutIdentity(2); for (int k = 0; k < 3; ++k) { dom.domainMin[k] = 0.1f; dom.domainMax[k] = 0.9f; }
    if (!parseCube(writeCube(dom), l, err) || l.domainIsDefault() || std::fabs(l.domainMin[0] - 0.1f) > 1e-6f) return false;
    if (!parseCube("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n", l, err) || l.size != 33) return false;
    if (parseCube("LUT_3D_SIZE 2\n0 0 0\n", l, err) || parseCube("hello\n", l, err) || parseCube("LUT_3D_SIZE 500\n", l, err)) return false;
    // .look: hex little-endian floats, RGB or RGBA, comments with tag-like text skipped
    std::string hex;
    const LutFile id2 = lutIdentity(2);
    for (float f : id2.data) { uint8_t b[4]; memcpy(b, &f, 4); char h[9]; snprintf(h, sizeof h, "%02X%02X%02X%02X", b[0], b[1], b[2], b[3]); hex += h; }
    if (!parseLook("<!-- <size>9</size> --><look><size>2</size><data>" + hex + "</data></look>", l, err) || l.size != 2 || l.data != id2.data) return false;
    if (parseLook("<look><size>2</size><data>ABC</data></look>", l, err)) return false;
    if (!parseLut("x.look", "<look><size>2</size><data>" + hex + "</data></look>", l, err) || !parseLut("x.cube", writeCube(id2), l, err)) return false;
    // lut3d_sample: an identity table leaves colours alone, trilinear and tetrahedral alike; a short table too
    const LutFile id5 = lutIdentity(5);
    for (bool tet : {false, true})
        for (const float c : {0.0f, 0.13f, 0.5f, 0.77f, 1.0f}) {
            const float in[3] = {c, 1 - c, c * 0.5f};
            float o[3];
            lut3dSample(id5.data, 5, in, tet, o);
            for (int k = 0; k < 3; ++k) if (std::fabs(o[k] - in[k]) > 1e-5f) return false;
        }
    const float in[3] = {0.2f, 0.4f, 0.6f};
    float o[3];
    lut3dSample(std::vector<float>(10, 0.5f), 5, in, false, o);
    if (o[0] != 0.2f || o[2] != 0.6f) return false;
    // the built-in looks are 33^3 and move colours
    LutFile warm;
    if (!builtinLut("warm", warm) || warm.size != 33 || builtinLutCount() != 8 || builtinLut("nope", warm)) return false;
    lut3dSample(warm.data, 33, in, false, o);
    return o[0] > in[0] && o[2] < in[2];
}
static bool lutColorLookupLayerRendersAndSaves() {
    Doc d = newDoc(4, 4, false);
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) { uint8_t* p = d.layers[0].img.at(x, y); p[0] = 200; p[1] = 100; p[2] = 50; p[3] = 255; }
    addAdjustmentLayer(d, ADJ_COLOR_LOOKUP);
    Image before, after;
    composite(d, before, {0, 0, 4, 4}, false);
    if (before.at(1, 1)[0] != 200 || before.at(1, 1)[2] != 50) return false;   // no table: identity
    LutFile mono;
    if (!builtinLut("monoContrast", mono)) return false;
    Adjustment& a = d.layers.back().adj;
    a.lutName = "Mono High Contrast"; a.lutSize = mono.size; a.lut = std::make_shared<const std::vector<float>>(mono.data);
    composite(d, after, {0, 0, 4, 4}, false);
    const uint8_t* q = after.at(1, 1);
    if (!(q[0] == q[1] && q[1] == q[2])) return false;                              // the look made it grey
    Adjustment back;
    if (!back.load(a.save()) || back.kind != ADJ_COLOR_LOOKUP || back.lutName != a.lutName || !back.lut || *back.lut != *a.lut) return false;
    // an adjustment saved before Color Lookup existed still loads
    Adjustment curves = Adjustment::make(ADJ_CURVES), c2;
    return c2.load(curves.save()) && !c2.lut;
}

// ---- layer comps, after PhotoCraft (crates/doc/src/comps.rs tests and engine/src/cmd/comps_cmds/tests.rs)
// a 64 x 64 white document with layer "A": a red square at (10, 12)-(20, 22)
static Doc compsDoc() {
    Doc d = newDoc(64, 64, true);
    Layer a = emptyLayer(d, "A");
    for (int y = 12; y < 22; ++y) for (int x = 10; x < 20; ++x) { uint8_t* p = a.img.at(x, y); p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255; }
    d.layers.push_back(a);
    return d;
}
static bool layerCompsCaptureIdsAndWarnings() {
    // capture_records_every_layer
    Doc d = compsDoc();
    ensureLayerUids(d);
    const std::vector<CompLayerState> s = captureCompStates(d);
    if (s.size() != 2 || !s[1].hasPosition || s[1].x != 10 || s[1].y != 12 || s[1].visible != 1 || !s[1].hasAppearance) return false;
    // missing_layers_and_ids: ids from 1, a deleted layer is a warning, Clear forgets it
    if (newLayerComp(d, "", true, true, true) != 0 || d.comps[0].id != 1 || d.comps[0].name != "Layer Comp 1" || nextCompId(d) != 2 || nextCompName(d) != "Layer Comp 2") return false;
    d.layers.pop_back();
    if (compMissingLayers(d, d.comps[0]) != 1) return false;
    clearCompWarnings(d, -1);
    if (compMissingLayers(d, d.comps[0]) != 0 || d.comps[0].states.size() != 1) return false;
    // a duplicated layer gets a uid of its own
    Doc e = compsDoc();
    ensureLayerUids(e);
    e.layers.push_back(e.layers.back());
    ensureLayerUids(e);
    return e.layers[1].uid != e.layers[2].uid && e.layers[1].uid && e.layers[2].uid;
}
static bool layerCompsApplyByFlagsAndCycle() {
    Doc d = compsDoc();
    newLayerComp(d, "Shown", true, true, true);                    // A visible at (10, 12), Normal, 100 %
    Layer& a = d.layers[1];
    a.visible = false; a.x += 5; a.y += 3; a.opacity = 0.5f; a.blend = BM_Multiply; a.effects.push_back(defaultEffect(FX_DROP_SHADOW));
    newLayerComp(d, "Hidden", true, true, true);
    d.layers[1].y += 1;   // edited since the last comp: applying another keeps this layout as the Last Document State
    // applying "Shown" restores everything; the layout before it becomes the Last Document State
    if (!applyCompById(d, d.comps[0].id)) return false;
    const Layer& l = d.layers[1];
    if (!l.visible || l.x != 0 || l.y != 0 || l.opacity != 1 || l.blend != BM_Normal || !l.effects.empty() || !d.hasLastDocumentState) return false;
    // cycling comps without editing keeps that first backup; Next wraps round
    if (!stepLayerComp(d, 1) || d.lastAppliedComp != d.comps[1].id || d.layers[1].visible || d.layers[1].x != 5) return false;
    if (!stepLayerComp(d, 1) || d.lastAppliedComp != d.comps[0].id) return false;
    if (d.lastDocumentState.states[1].visible != 0) return false;   // still the edited layout from before the first apply
    // a comp that applies only visibility leaves position and style alone
    d.comps[1].applyPosition = d.comps[1].applyAppearance = false;
    applyCompById(d, d.comps[1].id);
    if (d.layers[1].visible || d.layers[1].x != 0 || d.layers[1].opacity != 1) return false;
    // Restore Last Document State brings back the edited layout, every property
    if (!restoreLastDocumentState(d) || d.lastAppliedComp != 0 || d.layers[1].x != 5 || d.layers[1].opacity != 0.5f || d.layers[1].blend != BM_Multiply) return false;
    // update one property: only visibility refreshes, the recorded position stays
    d.layers[1].visible = true; d.layers[1].x = 20;
    updateLayerComp(d, 0, 1);
    return d.comps[0].states[1].visible == 1 && d.comps[0].states[1].x == 10;
}
static bool layerCompsGroupsArtboardsAndProjects() {
    // groups are recorded too: their visibility, and an artboard's place
    Doc d = newDoc(200, 120, false);
    const int board = newArtboard(d, {10, 10, 60, 60}, ARTBOARD_WHITE);
    newLayerComp(d, "Left", true, true, true);
    const int gid = d.artboards[board].groupId;
    setArtboardRect(d, board, {110, 10, 160, 60}, true);
    for (LayerGroup& g : d.groups) if (g.id == gid) g.visible = false;
    newLayerComp(d, "Right hidden", true, true, true);
    applyCompById(d, d.comps[0].id);
    bool groupShown = false;
    for (const LayerGroup& g : d.groups) if (g.id == gid) groupShown = g.visible;
    if (d.artboards[board].rect.x0 != 10 || !groupShown) return false;
    // saved and read back: comps, their states and the last applied one
    std::string err;
    const std::string path = (std::filesystem::temp_directory_path() / "chimera-comps.chimera").u8string();
    Doc back;
    if (!saveProject(d, path, err) || !openDoc(path, back, err)) return false;
    std::filesystem::remove(std::filesystem::u8path(path));
    if (back.comps.size() != 2 || back.comps[1].name != "Right hidden" || back.lastAppliedComp != d.lastAppliedComp) return false;
    for (size_t i = 0; i < d.layers.size(); ++i) if (back.layers[i].uid != d.layers[i].uid) return false;
    if (back.comps[1].states.size() != d.comps[1].states.size()) return false;
    applyCompById(back, back.comps[1].id);
    bool hidden = false;
    for (const LayerGroup& g : back.groups) if (g.id == gid) hidden = !g.visible;
    return hidden && back.artboards[board].rect.x0 == 110;
}

// ---------- Window > Styles, after PhotoCraft (crates/engine/src/presets/tests.rs styles tests)
static bool stylePresetsApplyAddClearAndNewFromLayer() {
    std::vector<StyleGroup> g = Styles::builtin();
    Layer a, b;
    int gi, ii;
    auto apply = [&](Layer& l, const char* name, bool add) { return Styles::find(g, name, gi, ii) && (Styles::applyToLayer(l, g[gi].items[ii], add), true); };
    if (!apply(a, "Gold", false) || !apply(b, "Gold", false) || a.effects.size() != 3 || b.effects.size() != 3) return false;
    // Shift-click adds; a plain apply replaces; Default Style clears
    if (!apply(a, "Black Stroke", true) || a.effects.size() != 4) return false;
    if (!apply(b, "Hollow", false) || b.effects.size() != 1 || b.fillOpacity != 0.0f) return false;
    if (!apply(b, "Default Style (None)", false) || !b.effects.empty() || b.fillOpacity != 1.0f) return false;
    // New Style from the layer, in a new group, applied elsewhere
    StylePreset fromA = Styles::fromLayer(a, Styles::uniqueName(g, "From A"), true, true);
    g[Styles::groupIndex(g, "Mine")].items.push_back(fromA);
    if (g.back().name != "Mine" || !apply(b, "From A", false) || b.effects.size() != 4) return false;
    if (Styles::find(g, "nope", gi, ii)) return false;
    // the swatch: the effect reaches outside the rounded square, which is opaque in the middle
    if (!Styles::find(g, "Outer Glow", gi, ii)) return false;
    const std::vector<uint8_t> px = Styles::thumbnail(g[gi].items[ii], 48, GlobalLight{});
    if (px.size() != 48 * 48 * 4) return false;
    return px[(7 * 48 + 24) * 4 + 3] > 0 && px[(24 * 48 + 24) * 4 + 3] == 255 && px[(0 * 48 + 0) * 4 + 3] < px[(7 * 48 + 24) * 4 + 3];
}
static bool stylePresetBlendingOptions() {
    // an explicit list saved with Multiply and Fill 40%, applied: the layer takes both
    StylePreset p; p.name = "Pending";
    LayerEffect st = defaultEffect(FX_STROKE); st.size = 6; st.color[0] = 0x12 / 255.0f; st.color[1] = 0x34 / 255.0f; st.color[2] = 0x56 / 255.0f;
    p.effects = {st}; p.hasBlend = true; p.blend = BM_Multiply; p.hasFill = true; p.fillOpacity = 0.4f;
    Layer l;
    Styles::applyToLayer(l, p, false);
    if (l.effects.size() != 1 || l.effects[0].size != 6 || l.blend != BM_Multiply || std::fabs(l.fillOpacity - 0.4f) > 1e-6f) return false;
    // a preset with no blending options but an explicit Opacity, added: only the opacity changes
    StylePreset faded; faded.name = "Faded"; faded.effects = {defaultEffect(FX_STROKE)}; faded.hasOpacity = true; faded.opacity = 0.4f;
    Layer m; m.blend = BM_Multiply; m.fillOpacity = 0.7f; m.opacity = 0.9f;
    Styles::applyToLayer(m, faded, true);
    if (m.blend != BM_Multiply || m.fillOpacity != 0.7f || m.opacity != 0.4f || m.effects.size() != 1) return false;
    // New Style without its blending options keeps none
    const StylePreset bare = Styles::fromLayer(m, "Bare", true, false);
    return !bare.hasBlend && !bare.hasFill && !bare.hasOpacity && bare.effects.size() == 1;
}
static bool stylePresetsFileAndGroupEdits() {
    std::vector<StyleGroup> g = Styles::builtin();
    StylePreset s; s.name = "Odd name = 100%"; s.hasBlend = true; s.blend = BM_Screen; s.hasOpacity = true; s.opacity = 0.25f;
    LayerEffect fx = defaultEffect(FX_BEVEL); fx.bevelStyle = BEVEL_PILLOW; fx.size = 9; s.effects = {fx, defaultEffect(FX_SATIN)};
    g[Styles::groupIndex(g, "My Styles")].items.push_back(s);
    const std::string text = Styles::save(g);
    std::vector<StyleGroup> back;
    if (!Styles::load(text, back) || Styles::save(back) != text || back.size() != 4 || back[3].items[0].name != s.name) return false;
    if (back[3].items[0].effects.size() != 2 || back[3].items[0].effects[0].bevelStyle != BEVEL_PILLOW || back[3].items[0].blend != BM_Screen) return false;
    std::vector<StyleGroup> junk;
    if (Styles::load("not styles\n", junk) || Styles::load("chimera-styles 1\nstyle orphan\n", junk)) return false;
    // names stay unique; a taken name refuses a rename
    if (Styles::uniqueName(g, "Gold") != "Gold 2" || Styles::uniqueName(g, "Fresh") != "Fresh") return false;
    if (Styles::uniqueGroupName(g, "Basics") != "Basics 1") return false;
    if (Styles::rename(g, 0, 1, "Gold") || !Styles::rename(g, 0, 1, "Big Shadow") || g[0].items[1].name != "Big Shadow") return false;
    if (Styles::renameGroup(g, 0, "Buttons") || !Styles::renameGroup(g, 0, "Basic")) return false;
    // move: to the end of another group, or a new group made for it
    const size_t n = g[2].items.size();
    if (!Styles::move(g, 0, 1, "Buttons") || g[2].items.size() != n + 1 || g[2].items.back().name != "Big Shadow") return false;
    if (!Styles::move(g, 2, 0, "Fresh Group", 0) || g.back().name != "Fresh Group" || g.back().items[0].name != "Glass") return false;
    return true;
}
// ---------- Contour Editor files and library, Scale Effects (after PhotoCraft crates/psd/src/shc.rs tests,
// contour_lib_cmds.rs and image_cmds.rs scale_effects)
static bool contourShcRoundTripsAndRejectsHostileInput() {
    FxContour cone; cone.name = "Cone"; cone.xy = {0, 0, 128 / 255.0f, 1, 1, 0}; cone.corners = {0, 1, 0};
    std::vector<uint8_t> bytes; std::string err;
    if (!Contours::writeShc({cone}, bytes, err) || bytes.size() < 4 || memcmp(bytes.data(), "8BFS", 4) != 0) return false;
    std::vector<FxContour> back;
    if (!Contours::parseShc(bytes, back, err) || back.size() != 1 || back[0].name != "Cone" || back[0].xy.size() != 6) return false;
    if (std::fabs(back[0].xy[2] - 128 / 255.0f) > 1e-6f || back[0].xy[3] != 1 || back[0].corners != std::vector<uint8_t>{0, 1, 0}) return false;
    // version 1 contours: no continuity flags (all smooth), "OK"
    const std::vector<uint8_t> v1 = {'8', 'B', 'F', 'S', 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 2, 0, 'O', 0, 'K', 0, 0, 0, 2,
                                     0, 0, 0, 0, 0, 255, 0, 255, 0, 0, 0, 0, 0, 0, 0, 255};
    if (!Contours::parseShc(v1, back, err) || back[0].name != "OK" || back[0].corners != std::vector<uint8_t>{0, 0} || back[0].xy[2] != 1) return false;
    // every truncation fails, as do a bad signature and an absurd count
    for (size_t cut = 0; cut < bytes.size(); ++cut)
        if (Contours::parseShc(std::vector<uint8_t>(bytes.begin(), bytes.begin() + cut), back, err)) return false;
    if (Contours::parseShc({'8', 'B', 'F', 'X', 0, 1, 0, 0, 0, 0}, back, err)) return false;
    if (Contours::parseShc({'8', 'B', 'F', 'S', 0, 1, 255, 255, 255, 255}, back, err)) return false;
    FxContour many; many.name = "x"; for (size_t i = 0; i <= Contours::SHC_MAX_POINTS; ++i) { many.xy.push_back(0); many.xy.push_back(0); }
    if (Contours::writeShc({many}, bytes, err)) return false;
    // names: a long one is capped without losing the next contour; non-ASCII survives
    FxContour longName = cone; longName.name = std::string(Contours::SHC_MAX_NAME_UNITS * 2, 'b');
    FxContour next = cone; next.name = "N\xC3\xA4" "chste \xF0\x9F\x98\x80";
    if (!Contours::writeShc({longName, next}, bytes, err) || !Contours::parseShc(bytes, back, err) || back.size() != 2) return false;
    return back[0].name.size() == Contours::SHC_MAX_NAME_UNITS && back[1].name == next.name;
}
static bool contourLibraryNamesAndFile() {
    std::vector<FxContour> lib;
    FxContour cone; cone.xy = {0, 0, 0.5f, 1, 1, 0}; cone.corners = {0, 1, 0};
    // a user contour never takes a standard contour's name, nor another user contour's
    if (Contours::add(lib, cone, "Cone") != "Cone 2" || Contours::add(lib, cone, "Mine") != "Mine" || Contours::add(lib, cone, "Mine") != "Mine 2") return false;
    if (Contours::add(lib, FxContour{}, "  ") != "Contour 4" || lib.back().xy.size() != 4) return false;   // Linear is stored as its curve
    if (!Contours::isStandardName("Linear") || Contours::isStandardName("Mine")) return false;
    const std::vector<FxContour> back = Contours::loadLibrary(Contours::saveLibrary(lib));
    if (back.size() != lib.size()) return false;
    for (size_t i = 0; i < lib.size(); ++i) if (back[i].name != lib[i].name || back[i].xy != lib[i].xy || back[i].corners != lib[i].corners) return false;
    // unusable entries are skipped, never refused
    if (Contours::loadLibrary("chimera-contours 1\nOne 0,0,0\nBad x\nTwo 0,0,0 1,1,1\n").size() != 1) return false;
    return Contours::loadLibrary("garbage").empty() && Contours::editable(FxContour{}).xy == std::vector<float>{0, 0, 1, 1};
}
static bool scaleEffectsSizesDistancesAndPatterns() {
    std::vector<LayerEffect> fx = {defaultEffect(FX_DROP_SHADOW), defaultEffect(FX_OUTER_GLOW), defaultEffect(FX_STROKE), defaultEffect(FX_SATIN),
                                   defaultEffect(FX_BEVEL), defaultEffect(FX_PATTERN_OVERLAY), defaultEffect(FX_COLOR_OVERLAY)};
    fx[4].soften = 2; fx[4].hasTexture = true; fx[4].patternScale = 0.5f;
    fx[5].patternScale = 0.02f;
    fx[2].paint = FXP_PATTERN; fx[2].patternScale = 8;
    const std::string colourBefore = fx[6].save();
    Contours::scaleEffects(fx, 0.25f);
    if (fx[0].distance != 1.25f || fx[0].size != 1.25f || fx[1].size != 1.25f || fx[2].size != 0.25f) return false;
    if (fx[3].distance != 2.75f || fx[3].size != 3.5f || fx[4].size != 1.25f || fx[4].soften != 0.5f || fx[4].patternScale != 0.125f) return false;
    // pattern scales stay within 1..1000 %: 2 % at a quarter is 1 %, not 0.5 %
    if (fx[5].patternScale != 0.01f || fx[6].save() != colourBefore) return false;
    Contours::scaleEffects(fx, 10);
    return fx[2].patternScale == 10 && fx[0].distance == 12.5f;
}
// ---------- layer styles and Blend If on groups (Photoshop styles groups too: the group renders isolated, its effects
// and Blend If apply to the merged result)
static Doc styledGroupDoc() {
    Doc d = newDoc(40, 40, false);
    d.layers[0] = solidLayer(d, "bg", 255, 255, 255);
    d.layers.push_back(solidLayer(d, "square", 0, 0, 0));
    for (int y = 0; y < 40; ++y) for (int x = 0; x < 40; ++x) if (x < 10 || x >= 20 || y < 10 || y >= 20) d.layers[1].img.at(x, y)[3] = 0;
    d.layers.push_back(solidLayer(d, "none", 0, 0, 0, 0));
    groupLayers(d, {1, 2});
    return d;
}
static bool groupDropShadowRendersEvenInAFarTile() {
    Doc d = styledGroupDoc();
    Image plain; composite(d, plain, {0, 0, 40, 40}, false);
    if (plain.at(17, 22)[0] != 255) return false;
    d.groups[0].effects.push_back(defaultEffect(FX_DROP_SHADOW));
    d.groups[0].effects.back().enabled = true;
    if (!groupHasStyle(d.groups[0])) return false;
    Image full; composite(d, full, {0, 0, 40, 40}, false);
    Image tile; composite(d, tile, {15, 21, 20, 25}, false);   // a region away from the group's pixels sees the shadow
    if (full.at(17, 22)[0] > 200 || tile.at(17, 22)[0] != full.at(17, 22)[0] || full.at(5, 5)[0] != 255) return false;
    d.groups[0].effectsOn = false;
    Image off; composite(d, off, {0, 0, 40, 40}, false);
    return off.at(17, 22)[0] == 255 && !groupHasStyle(d.groups[0]);
}
static bool groupBlendIfAndFillApplyToTheMergedGroup() {
    Doc d = styledGroupDoc();
    d.groups[0].blendIf[0][0][0] = d.groups[0].blendIf[0][0][1] = 128;   // This Layer: hide below mid grey
    Image out; composite(d, out, {0, 0, 40, 40}, false);
    if (out.at(15, 15)[0] != 255) return false;   // the black square is hidden
    Doc f = styledGroupDoc();
    f.groups[0].fillOpacity = 0;   // Fill 0: the group's pixels go, its stroke stays
    LayerEffect st = defaultEffect(FX_STROKE); st.enabled = true; st.size = 2; st.color[0] = 1; st.color[1] = st.color[2] = 0;
    f.groups[0].effects.push_back(st);
    composite(f, out, {0, 0, 40, 40}, false);
    return out.at(15, 15)[0] == 255 && out.at(15, 15)[1] == 255 && out.at(10, 15)[0] > 200 && out.at(10, 15)[1] < 60;   // the stroke (inside by default)
}
static bool groupStyleSurvivesProjectAndPsd() {
    Doc d = styledGroupDoc();
    LayerGroup& g = d.groups[0];
    g.effects.push_back(defaultEffect(FX_OUTER_GLOW)); g.effects.back().enabled = true; g.effects.back().size = 7;
    g.fillOpacity = 0.5f; g.blendIf[1][1][3] = 200;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "chimera-group-style-selftest.chimera";
    std::string error; Doc loaded;
    const bool ok = saveProject(d, file.u8string(), error) && openDoc(file.u8string(), loaded, error);
    std::error_code ec; std::filesystem::remove(file, ec);
    if (!ok || loaded.groups.size() != 1) return false;
    const LayerGroup& lg = loaded.groups[0];
    if (lg.effects.size() != 1 || lg.effects[0].kind != FX_OUTER_GLOW || lg.effects[0].size != 7 || lg.fillOpacity != 0.5f || lg.blendIf[1][1][3] != 200) return false;
    // and through Photoshop's format: the folder record carries lfx2, Fill and the blending ranges
    std::vector<uint8_t> bytes;
    if (Psd::exportPsdBytes(d, bytes)) return false;
    Doc back;
    if (!Psd::importPsdBytes(bytes, back, error) || back.groups.size() != 1) return false;
    const LayerGroup& pg = back.groups[0];
    return pg.effects.size() == 1 && pg.effects[0].kind == FX_OUTER_GLOW && std::fabs(pg.fillOpacity - 0.5f) < 0.01f && pg.blendIf[1][1][3] == 200;
}
// ---------- the gradient editor's stops: a new stop takes the colour the gradient has there (adding changes nothing),
// opacity stops start opaque, and a gradient keeps two stops
static bool gradientEditorStopsAddMoveRemove() {
    FxGradient g;   // black to white
    std::array<float, 4> before[11];
    for (int i = 0; i <= 10; ++i) before[i] = fxGradientSample(g, i / 10.0f);
    const int c = fxGradientAddColourStop(g, 0.3f);
    if (c != 2 || g.stops.size() != 12 || std::fabs(g.stops[9] - 0.3f) > 1e-5f) return false;
    for (int i = 0; i <= 10; ++i) for (int k = 0; k < 4; ++k) if (std::fabs(fxGradientSample(g, i / 10.0f)[k] - before[i][k]) > 1e-4f) return false;
    g.stops[9] = 1; g.stops[10] = g.stops[11] = 0;   // the middle stop red
    if (fxGradientSample(g, 0.3f)[0] != 1 || fxGradientSample(g, 0.3f)[1] != 0) return false;
    g.stops[8] = 0.6f;                              // moved: stops stay unsorted in storage, sampled in order
    if (fxGradientSample(g, 0.6f)[0] != 1 || fxGradientSample(g, 0.3f)[0] != 0.5f) return false;
    const int o = fxGradientAddOpacityStop(g, 0.5f);
    if (o != 2 || g.opacity.size() != 6 || fxGradientSample(g, 0.5f)[3] != 1) return false;
    g.opacity[5] = 0;
    if (fxGradientSample(g, 0.5f)[3] != 0 || std::fabs(fxGradientSample(g, 0.25f)[3] - 0.5f) > 1e-5f) return false;
    if (!fxGradientRemoveStop(g, false, 2) || !fxGradientRemoveStop(g, true, 2)) return false;
    if (fxGradientRemoveStop(g, false, 0) || fxGradientRemoveStop(g, true, 1) || fxGradientRemoveStop(g, false, 5)) return false;   // two stay
    return g.stops.size() == 8 && fxGradientSample(g, 0.5f)[3] == 1;
}
int runSelfTests() {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"group opacity applies once", groupOpacityAppliesOnce},
        {"group mask restricts composite", groupMaskRestrictsComposite},
        {"non-contiguous group selection rejected", rejectsNonContiguousSelection},
        {"nested group walk, path and inherited lock", nestedGroupsWalkAndLock},
        {"pass-through and isolated group blending", groupPassThroughAndIsolation},
        {"clipping uses group composite alpha", clippingUsesGroupComposite},
        {"nested group project round trip", nestedGroupRoundTrip},
        {"named paths and work path project round trip", namedPathsAndWorkPathSurviveProjectRoundTrip},
        {"named path save, duplicate, rename, delete and clipping", namedPathCommandsFollowPhotoshopRules},
        {"vector masks render, persist and rasterize", vectorMaskRendersSavesAndRasterizes},
        {"linked vector masks move with layer contents", linkedVectorMasksMoveWithTheirLayer},
        {"vector-mask path edits survive undo and redo", vectorMaskPathUndoRedoRestoresRaster},
        {"empty vector masks reveal the whole layer", emptyVectorMasksRevealEverything},
        {"adding a vector mask converts Background in one undo step", addVectorMaskConvertsBackgroundAndUndoesAsOneStep},
        {"Make Selection dialog rendering and operations", pathSelectionDialogRenderingAndOperations},
        {"Custom shape presets fit and preserve Bezier geometry", customShapePresetsFitAndPreserveBezierGeometry},
        {"Canvas path context hit follows outline and zoom", canvasPathContextHitUsesOutlineAndScreenTolerance},
        {"Path components respect boolean operations", pathComponentsRespectBooleanOperations},
        {"Path components can be picked and moved", pathComponentsCanBePickedAndMoved},
        {"Path components can be copied for Alt-drag", pathComponentsCanBeCopiedForAltDrag},
        {"Path components merge their coverage", pathComponentsMergeTheirCoverage},
        {"Path components can be arranged as units", pathComponentsCanBeArrangedAsUnits},
        {"Selected path components align and distribute", selectedPathComponentsAlignAndDistribute},
        {"Path transform moves anchors and handles around its center", pathTransformMovesAnchorsAndHandlesAroundItsCenter},
        {"Path transform quad maps Bezier controls and rejects folds", pathTransformQuadMapsBezierControlsAndRejectsFolds},
        {"Pen finish undo and redo keep their path target", penFinishUndoRedoKeepsItsPathTarget},
        {"Direct Selection marquee picks and moves anchors", directSelectionMarqueePicksAndMovesAnchors},
        {"Custom shape preset library persists named paths", customShapePresetLibraryPersistsNamedPaths},
        {"Fill Path honours contents and selection", pathFillHonoursDialogContentsAndSelection},
        {"Stroke Path pressure tapers both ends", pathStrokeDialogPressureTapersBothEnds},
        {"vector trace contour orientation and bounds", traceContourOrientationAndCount},
        {"selection tracing preserves rectangle corners", tracedRectangleHasCorners},
        {"freehand path fitting follows curve fixtures", freehandTraceFitsFixtures},
        {"freehand path fitting rejects hostile input", freehandTraceRejectsHostileInput},
        {"Freeform Pen fits curves and applies close tolerance", freeformPenFitsCurvesAndUsesPhotoShopCloseTolerance},
        {"Pen Rubber Band preview defaults off without hiding other pens", penRubberBandPreviewDefaultsOffAndLeavesOtherPensOn},
        {"Pen Alt breaks the outgoing handle", penAltBreaksTheOutHandleWithoutMovingTheIncomingCurve},
        {"Pen Alt grabs the last anchor's handles independently", penAltGrabsTheLastAnchorHandlesIndependently},
        {"Pen Auto Add/Delete edits segments and interior anchors", penAutoAddDeleteEditsSegmentsAndInteriorAnchors},
        {"Pen resumes open paths from either endpoint", penResumesOpenPathsFromEitherEndpoint},
        {"Curvature Pen uses chordal handles and reflows", curvaturePenUsesChordalHandlesAndReflowsTheLoop},
        {"Curvature Pen honors corners and open endpoints", curvaturePenHonorsCornersAndOpenEndpoints},
        {"Curvature Pen keeps coincident anchors finite", curvaturePenCoincidentAnchorsKeepFiniteHandles},
        {"Curvature Pen double-click toggles corner and smooth points", curvaturePenDoubleClickTogglesCornerAndSmoothPoints},
        {"path corner detection has bounded work", pathCornerDetectionWorkIsBounded},
        {"path tracing rejects invalid masks", pathContoursRejectInvalidMasks},
        {"deep knockout uses the Background floor", deepKnockoutUsesBackgroundFloor},
        {"partial pass-through group isolates adjustments", partialPassThroughGroupIsIsolated},
        {"group knockout uses composite shape", groupKnockoutUsesItsCompositeShape},
        {"paragraph text wraps and keeps legacy projects readable", paragraphTextWrapsAndPersists},
        {"type follows and saves a Bezier path", textFollowsBezierPathAndPersists},
        {"text path placement respects open ends and closed seams", textPathPlacementRangeBehaves},
        {"paragraph alignment applies independently", textParagraphAlignmentAppliesPerParagraph},
        {"paragraph spacing moves later paragraphs", textParagraphSpacingMovesFollowingParagraphs},
        {"paragraph indents affect placement and wrapping", textParagraphIndentsAffectPlacementAndWrapping},
        {"Type justification fills wrapped lines", textJustificationFillsWrappedLines},
        {"Type paragraph formatting follows selection and caret", typeParagraphStyleEditsSelectionAndCaret},
        {"rich text runs normalize UTF-8 and persist", richTextRunsNormalizeAndPersist},
        {"rich text run styles map by Unicode character", richTextStylesMapToUnicodeCharacters},
        {"rich text run size and tracking affect layout and rasterization", richTextRunMetricsAffectLayoutAndInk},
        {"rich text run leading affects line baselines", richTextRunLeadingControlsSubsequentLineBaseline},
        {"rich text run scale and baseline shift affect glyph geometry", richTextRunTransformsMatchPhotoCraft},
        {"rich text faux bold and italic affect rasterized glyphs", richTextFauxBoldAndItalicAffectInk},
        {"rich text underline and strikethrough use font metrics", richTextUnderlineAndStrikeUseFontMetrics},
        {"type tool word boundaries", typeWordBoundariesMatchPhotoCraft},
        {"type double-click word selection uses Unicode alphanumeric runs", typeDoubleClickWordRangesMatchPhotoCraft},
        {"type document-edge movement preserves Shift anchor", typeDocumentEdgeMovementMatchesPhotoCraft},
        {"type navigation shortcuts respect spacing modifiers", typeNavigationShortcutsMatchPhotoCraft},
        {"vertical Type arrow keys follow columns", verticalTypeArrowsFollowTextColumns},
        {"Type Home and End follow visual editor rows", typeEditorHomeEndFollowVisualRows},
        {"Type metric shortcuts step each selected character", typeCharacterMetricsStepPerRun},
        {"Type Character panel leading edits selected runs", typeLeadingPanelEditsSelectedRun},
        {"Type Character panel baseline shift edits selected runs", typeBaselinePanelEditsSelectedRun},
        {"Type Character panel horizontal scale edits selected runs", typeHorizontalScalePanelEditsSelectedRun},
        {"Type Character panel vertical scale edits selected runs", typeVerticalScalePanelEditsSelectedRun},
        {"Crop Classic Mode keeps Show Cropped Area on and guards H/P", cropClassicModeKeepsShowAreaAndShortcutRules},
        {"Crop frame Undo and Redo use crop history", cropFrameUndoRedoUsesItsOwnHistory},
        {"Crop Front Image preserves resolution units", cropFrontImageUsesCurrentDocumentAndUnits},
        {"Crop Front Image shortcut respects input modifiers", cropFrontImageShortcutUsesUnmodifiedCropInput},
        {"Crop hidden frame returns on demand", cropHiddenFrameRestoresOnlyOnDemand},
        {"Type style shortcuts toggle selected character runs", typeCharacterStyleShortcutsToggleSelections},
        {"rich text all caps changes rasterized glyphs and persists", richTextAllCapsRendersAndPersists},
        {"Type edits preserve character and paragraph runs", typeEditingPreservesCharacterAndParagraphRuns},
        {"Type tabs use PhotoCraft tab stops and wrap widths", typeTabsUsePhotoCraftStops},
        {"Type size edits respect selection scope", typeSizeEditsRespectSelectionScope},
        {"Type tracking edits respect selection scope", typeTrackingEditsRespectSelectionScope},
        {"Type font edits respect selection scope", typeFontEditsRespectSelectionScope},
        {"manual Type pair kerning starts from font metrics", typeManualPairKerningStartsFromMetrics},
        {"type modified deletion uses PhotoCraft boundaries", typeModifiedDeletionMatchesPhotoCraft},
        {"type multi-click count cycle matches PhotoCraft", typeMultiClickCountsMatchPhotoCraft},
        {"type multi-click selects word, line, paragraph and all", typeMultiClickRangesMatchPhotoCraft},
        {"type caret actions restart blink phase", typeCaretActionsRestartBlink},
        {"type hit testing follows nested group visibility", typeHitVisibilityFollowsNestedGroups},
        {"warp styles parse and round-trip their names", warpStylesParseAndRoundTrip},
        {"warp presets at bend 0 are the identity", warpPresetsAtBendZeroAreIdentity},
        {"warp presets match Photoshop's renders", warpPresetsMatchPhotoshop},
        {"Warp Text styles bend as PhotoCraft's", warpTextStylesBehaveAsPhotoCraft},
        {"Warp Text draws, saves and reads back", warpTextRendersAndPersists},
        {"text layer name skips leading blank lines", textLayerNameSkipsLeadingBlankLines},
        {"smart quotes use opening and closing context", smartQuotesMapOpeningAndClosingContext},
        {"typed smart quotes use caret context", typedSmartQuotesUseTheExistingCaretContext},
        {"type unit conversion follows document resolution", typeUnitsFollowResolution},
        {"text summary follows first character run", textSummaryFollowsFirstStyleRun},
        {"rich text runs survive project round trip", richTextRunsSurviveProjectRoundTrip},
        {"trailing empty paragraph keeps its character style", trailingEmptyParagraphKeepsItsStyle},
        {"recent font history de-duplicates and trims", recentFontsMoveForwardAndRespectCaps},
        {"area many disjoint components union like pairwise fold", areaManyDisjointComponentsUnion},
        {"area rectangle band is its width", areaRectangleBandIsItsWidth},
        {"area triangle band is its narrowest row", areaTriangleBandIsNarrowestRow},
        {"area hole splits the row", areaHoleSplitsTheRow},
        {"area intersect and exclude follow Photoshop ops", areaIntersectAndExcludeFollowOps},
        {"area curves are flattened", areaCurvesAreFlattened},
        {"area combined overlap hides inner edges", areaCombinedOverlapHidesInnerEdges},
        {"area component without edges is left out", areaComponentWithoutEdgesLeftOut},
        {"area too many components give no area", areaTooManyComponentsGiveNoArea},
        {"area path bounds need finite small points", areaPathBoundsNeedFiniteSmallPoints},
        {"area nextRow skips the narrow top", areaNextRowSkipsNarrowTop},
        {"area nextRow from far above still finds rows", areaNextRowFromFarAboveFindsRows},
        {"area tall edge survives rounding at its end", areaTallEdgeSurvivesRounding},
        {"area slanted hole is never spanned", areaSlantedHoleNeverSpanned},
        {"area vertical maps columns right to left", areaVerticalMapsColumnsRightToLeft},
        {"area degenerate and hostile paths give no area", areaDegenerateAndHostilePathsGiveNoArea},
        {"area text stays inside ellipse and hides overflow", areaTextStaysInsideEllipseAndHidesOverflow},
        {"area text aligns, justifies and stacks paragraphs", areaTextAlignsJustifiesAndStacksParagraphs},
        {"area text splits around hole and skips narrow span", areaTextSplitsAroundHoleAndSkipsNarrowSpan},
        {"area text vertical, fill, detach, persist and path target", areaTextVerticalFillDetachPersistAndPathTarget},
        {"RTL text is reordered by bidi levels and direction", rtlTextIsReordered},
        {"paragraph direction edits per paragraph, persists and places RTL caret", paragraphDirectionEditsPerParagraphAndPersists},
        {"bidi Auto RTL, trailing punctuation and area type RTL", bidiAutoPunctuationAndAreaRtl},
        {"IME preedit updates replace in place and commit finalises", imePreeditReplacedAndCommitFinalises},
        {"empty IME events never delete the active selection", emptyImeEventsNeverDeleteSelection},
        {"IME surrounding deletion, directional offsets and CJK fallback", imeDeleteSurroundingAndDirectionalOffsets},
        {"font family style discovery, sorting and face selection", fontFamilyStylesDiscoveryAndSelection},
        {"OpenType feature toggles, Numerals presets and persistence", openTypeFeatureTogglesNumeralsAndPersistence},
        {"OpenType GSUB table inspection and live glyph shaping", openTypeGsubShapingChangesGlyphs},
        {"Character panel size and tracking presets match PhotoCraft", characterPanelPresetsAndLabelsMatchPhotoCraft},
        {"Type kerning modes, anti-alias coverage and text10 persistence", typeKerningAndAntiAliasModesAndPersistence},
        {"closed path forward and backward hits clamp at text endpoints", closedPathForwardAndBackwardHitNearEndpoints},
        {"open path hits keep endpoint clamping", openPathHitsKeepEndpointClamping},
        {"closed path upstream caret round-trips across the seam", closedPathUpstreamCaretSeamRoundtrip},
        {"caret hits type on a path along the curve", caretHitsTypeOnPathAlongCurve},
        {"path placement effective range rejects malformed and inverted ranges", typePathEffectiveRangeRejectsMalformedAndInverted},
        {"path flip remaps interval and shortened paths clamp safely", typePathFlipRemapsIntervalAndClampsShortenedPath},
        {"type transform frame and 38pt move reach match PhotoCraft", typeTransformFrameAndMoveReachMatchPhotoCraft},
        {"type cancel shortcut respects Ctrl+. and active IME composition", typeCancelShortcutFollowsCtrlPeriodAndImeRules},
        {"paragraph box resize rewraps lines cleanly", typeParagraphBoxResizeRewrapsLines},
        {"locked group prevents editing descendant text layer", typeLockedLayerAndGroupPreventEditing},
        {"size presets follow pixel and millimetre type units", typeSizePresetsFollowPixelAndMillimetreUnits},
        {"closed path aligned text keeps every cluster visible", closedPathAlignedClustersStayVisible},
        {"Alt paragraph box resize mirrors about centre and clamps at 4px", typeAltBoxResizeMirrorsAndClampsAtMinimum},
        {"paragraph box overflow clips lines and enlarges handle 2", typeParagraphBoxOverflowClipsAndEnlargesHandle},
        {"path target rejects 1-anchor, over-cap, hidden and outside clicks", typePathTargetRejectsOneAnchorOverCapHiddenAndOutside},
        {"open path body drag clamps endpoints by alignment", typePathMovedOpenRangeClampsEndpointsByAlignment},
        {"IME external edit invalidation, reversed selection and empty snapshot", typeImeExternalEditAndReversedSelectionAndEmptySnapshot},
        {"Type Mask Escape commit/cancel and IME rules match PhotoCraft", typeMaskEscapeAndPlaceholderRulesMatchPhotoCraft},
        {"Type hover cursor distinguishes area, path, editing, mask, drag and existing text", typeHoverCursorFollowsPhotoCraftRules},
        {"artboard handles resize, flip and keep proportions", artboardHandlesResizeFlipAndKeepProportions},
        {"artboards place, number and grow the canvas", artboardsPlaceAndGrowTheCanvas},
        {"artboard + buttons add beside and Alt duplicates contents", artboardPlusButtonsAddBesideAndAltDuplicates},
        {"artboard moves grow the canvas every way", artboardMovesGrowTheCanvasEveryWay},
        {"artboard resize keeps contents and shapes stay whole", artboardResizeKeepsContentsAndShapesStayWhole},
        {"artboard duplicate copies nested groups", artboardDuplicateCopiesNestedGroups},
        {"artboard canvas growth keeps everything aligned", artboardGrowCanvasKeepsEverythingAligned},
        {"layer style distances, chamfer, spread and tent blurs match PhotoCraft", LayerFxTests::distancesAndBlurs},
        {"layer style gradients snap and sample corners; light offsets", LayerFxTests::gradientsAndLight},
        {"layer style bevels: smooth, chisel facets, emboss and pillow", LayerFxTests::bevelsMatchPhotoCraft},
        {"chisel bevels: sharp edges, no ripple on oblique edges, round shapes, degenerate maps", LayerFxTests::chiselDistancesMatchPhotoCraft},
        {"layer style glows, shadows, noise and satin match Photoshop's readings", LayerFxTests::glowsShadowsAndSatin},
        {"layer style inside Stroke Emboss blends with the layer", LayerFxTests::strokeEmbossCountsInside},
        {"layer style stack composites: shadow, Fill 0 % stroke, overlay, switch, round trip", LayerFxTests::compositesOverBackdrop},
        {"Blend If ranges, Gray and levels weigh as Photoshop", blendIfRangesWeighAsPhotoshop},
        {"Blend If hides by This Layer and Underlying Layer, hard points inclusive, saved", blendIfHidesByThisAndUnderlying},
        {"Color Lookup .3dl shapers, meshes and refusals match Photoshop", lutThreeDlShapersMatchPhotoshop},
        {"Color Lookup .cube / .look parsing, domains, sampling and built-in looks", lutCubeLookAndSampling},
        {"Color Lookup adjustment layer renders, saves and reads old projects", lutColorLookupLayerRendersAndSaves},
        {"layer comps capture, ids, duplicated layers and warnings", layerCompsCaptureIdsAndWarnings},
        {"layer comps apply by their flags, cycle, keep the Last Document State, update one property", layerCompsApplyByFlagsAndCycle},
        {"layer comps record groups and artboards, and survive the project file", layerCompsGroupsArtboardsAndProjects},
        {"styles apply, add, clear, New Style from a layer, swatches", stylePresetsApplyAddClearAndNewFromLayer},
        {"styles carry blending options, an Opacity on its own", stylePresetBlendingOptions},
        {"styles file round trip, unique names, rename and move", stylePresetsFileAndGroupEdits},
        {"contour .shc files round trip, version 1, hostile input, long names", contourShcRoundTripsAndRejectsHostileInput},
        {"user contours: unique names, Linear as a curve, the library file", contourLibraryNamesAndFile},
        {"Scale Effects: sizes, distances, pattern scales kept in range", scaleEffectsSizesDistancesAndPatterns},
        {"a group's drop shadow, even in a tile away from its pixels; Show Effects off", groupDropShadowRendersEvenInAFarTile},
        {"a group's Blend If and Fill apply to the merged group", groupBlendIfAndFillApplyToTheMergedGroup},
        {"a group's style survives a project and a PSD round trip", groupStyleSurvivesProjectAndPsd},
        {"gradient editor: stops added where they change nothing, moved, opacity stops, two kept", gradientEditorStopsAddMoveRemove},
    };
    int total = (int)(sizeof(tests) / sizeof(tests[0]));
    int failed = 0;
    for (const Test& test : tests) {
        const bool passed = test.run();
        fprintf(stderr, "selftest: %s: %s\n", passed ? "PASS" : "FAIL", test.name);
        if (!passed) ++failed;
    }
    extern int runCropSelfTests(int& totalOut);
    failed += runCropSelfTests(total);
    extern int runMergeSelfTests(int& totalOut);
    failed += runMergeSelfTests(total);
    extern int runPsdSelfTests(int& totalOut);
    failed += runPsdSelfTests(total);
    extern int runCodecSelfTests(int& totalOut);
    failed += runCodecSelfTests(total);
    extern int runFilterSelfTests(int& totalOut);
    failed += runFilterSelfTests(total);
    extern int runMenuSelfTests(int& totalOut);
    failed += runMenuSelfTests(total);
    extern int runArtboardSelfTests(int& totalOut);
    failed += runArtboardSelfTests(total);
    extern int runToolsSelfTests(int& totalOut);
    failed += runToolsSelfTests(total);
    extern int runIccLutSelfTests(int& totalOut);
    failed += runIccLutSelfTests(total);
    extern int runSpellSelfTests(int& totalOut);
    failed += runSpellSelfTests(total);
    extern int runBrushEngineSelfTests(int& totalOut);
    failed += runBrushEngineSelfTests(total);
    fprintf(stderr, "selftest: %d/%d passed\n", total - failed, total);
    return failed ? 1 : 0;
}
