// Chimera - the app: the document being edited, the tools and the windows round it.
#pragma once
#include "doc.h"
#include "ops.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct SDL_Window;

namespace App {
inline constexpr char PATH_VECTOR_MASK_TARGET[] = "\x1fvector-mask";
inline constexpr char PATH_SHAPE_LAYER_TARGET[] = "\x1fshape-layer-path";
struct CustomShapePreset { std::string name; BezierPath path; };
struct PenFinishRecord {
    std::string target, historyName;
    int subpath = -1, toolbar = -1, layer = -1;
    std::uint64_t finishedSignature = 0, resumedSignature = 0;
    bool resumed = false;
};
// status: told each loading step (what, 0..1) for the splash; nullptr: no splash
void init(SDL_Window* win, const std::string& prefDir, void (*status)(const char* what, float progress) = nullptr);
bool open(const std::string& path);               // a picture or a .chimera project
void frame();                                    // draws the whole window (ImGui)
bool wantsQuit();
void requestQuit();
void dropFile(const std::string& path);          // a file dropped on the window
// for --capture: run a little scripted session (open, select subject, mask...) before the screenshot
void script(const std::string& what);
bool busy();                                    // a Changeling still running (--capture waits for it)
bool customShapeFitPath(const BezierPath& source, float x0, float y0, float x1, float y1, bool keepRatio, BezierPath& result);
bool saveCustomShapeLibrary(const std::filesystem::path& file, const std::vector<CustomShapePreset>& presets, std::string& error);
bool loadCustomShapeLibrary(const std::filesystem::path& file, std::vector<CustomShapePreset>& presets, std::string& error);
bool pathContextHit(const BezierPath& path, float x, float y, float zoom, float tolerancePixels);
int pathComponentAt(const BezierPath& path, float x, float y, float zoom, float tolerancePixels);
bool movePathComponents(BezierPath& path, const std::vector<int>& componentHeads, float dx, float dy);
bool copyPathComponents(BezierPath& path, const std::vector<int>& componentHeads, std::vector<int>& copiedHeads);
enum PathArrange { PATH_SEND_TO_BACK, PATH_SEND_BACKWARD, PATH_BRING_FORWARD, PATH_BRING_TO_FRONT, PATH_REVERSE_COMPONENTS };
bool arrangePathComponents(BezierPath& path, const std::vector<int>& componentHeads, PathArrange action, std::vector<int>& arrangedHeads);
enum PathAlign { PATH_ALIGN_LEFT, PATH_ALIGN_HORIZONTAL_CENTERS, PATH_ALIGN_RIGHT, PATH_ALIGN_TOP, PATH_ALIGN_VERTICAL_CENTERS, PATH_ALIGN_BOTTOM };
enum PathDistribute { PATH_DISTRIBUTE_LEFT, PATH_DISTRIBUTE_HORIZONTAL_CENTERS, PATH_DISTRIBUTE_RIGHT, PATH_DISTRIBUTE_TOP, PATH_DISTRIBUTE_VERTICAL_CENTERS, PATH_DISTRIBUTE_BOTTOM };
bool alignPathComponents(BezierPath& path, const std::vector<int>& componentHeads, PathAlign alignment);
bool distributePathComponents(BezierPath& path, const std::vector<int>& componentHeads, PathDistribute distribution);
bool mergePathComponents(const BezierPath& path, double tolerance, BezierPath& merged, std::string& error);
bool transformPath(BezierPath& path, float scaleX, float scaleY, float degrees);
bool transformPathQuad(const BezierPath& path, const std::array<std::array<float, 2>, 4>& quad, BezierPath& result);
bool recordPenFinish(Doc& doc, History& history, std::vector<PenFinishRecord>& records, const std::string& target,
                     int subpath, int toolbar, const std::string& historyName, bool pushSnapshot);
bool stepPenFinishHistory(Doc& doc, History& history, std::vector<PenFinishRecord>& records, std::string& target,
                          bool redo, int& penSubpath, int& toolbar);
bool fitFreeformPenPath(const std::vector<std::array<double, 2>>& points, float zoom, double tolerance, Subpath& result);
bool penPreviewLineVisible(bool standardPen, bool rubberBandEnabled);
bool dragPenOutHandle(Knot& knot, float x, float y, bool standardPen, bool altHeld, bool alreadyBroken, bool forceLinked);
bool penHandleAt(const Knot& knot, float x, float y, float zoom, bool& incoming);
enum AutoAnchorEdit { AUTO_ANCHOR_NONE, AUTO_ANCHOR_ADDED, AUTO_ANCHOR_DELETED };
AutoAnchorEdit autoAddDeletePathAnchor(BezierPath& path, float x, float y, float zoom, bool enabled, bool shiftHeld,
                                       int& affectedSubpath, int& affectedKnot);
bool findOpenPathEndpoint(const BezierPath& path, float x, float y, float zoom, int& subpath, bool& reverse);
void reversePathSubpath(Subpath& subpath);
void refreshCurvaturePath(Subpath& subpath);
bool hitCurvatureAnchor(const BezierPath& path, float x, float y, float zoom, int& subpath, int& knot);
bool toggleCurvaturePathPoint(Subpath& subpath, int knot);
std::vector<std::array<int, 2>> pathAnchorsInRect(const BezierPath& path, float x0, float y0, float x1, float y1);
bool movePathAnchors(BezierPath& path, const std::vector<std::array<int, 2>>& anchors, float dx, float dy);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs): SDL2 IME composition events.
bool imeActive();
bool imeComposing();
void imePreedit(const char* text, int start, int length);
void imeCommit(const char* text);
}
