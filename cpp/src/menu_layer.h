// Chimera - Layer menu algorithms and helpers, after PhotoCraft
// (crates/engine/src/cmd/layer_css_cmds.rs, layer_menu_cmds.rs, layer_multi_cmds/align.rs,
// vector_cmds.rs, crates/algo/src/matting.rs).
#pragma once
#include "doc.h"
#include <string>
#include <vector>

namespace MenuLayer {

// ---- Copy CSS (after PhotoCraft crates/engine/src/cmd/layer_css_cmds.rs) ----
std::string cssNumber(double v);
std::string cssPosition(double v);
std::string cssClassName(const std::string& name);
std::string cssQuoted(const std::string& s);
Rect layerContentBounds(const Doc& d, const Layer& l);
std::string layerCssRule(const Doc& d, int zIndex, const Layer& l);
std::string copyCssForLayers(const Doc& d, const std::vector<int>& layerIndices);

// ---- Layer > New / Delete / Slice / Rasterize ----
bool layerViaCopyOrCut(Doc& d, bool cut);
bool layerFromBackground(Doc& d, const std::string& newName);
bool backgroundFromLayer(Doc& d);
int deleteHiddenLayers(Doc& d);
bool frameFromLayer(Doc& d, int layerIdx);
bool newLayerBasedSlice(Doc& d, int layerIdx);
bool exportSingleLayer(const Doc& d, int layerIdx, const std::string& path, std::string& err);

enum RasterizeTarget {
    RAST_TYPE = 0, RAST_SHAPE, RAST_FILL, RAST_VECTOR_MASK,
    RAST_SMART_OBJECT, RAST_LAYER_STYLE, RAST_LAYER, RAST_ALL_LAYERS
};
int rasterizeLayers(Doc& d, const std::vector<int>& indices, RasterizeTarget target);

// ---- Layer Style > Create Layer (after PhotoCraft layer_menu_cmds.rs create_layer) ----
int createLayersFromStyle(Doc& d, int layerIdx);

// ---- Layer Mask / Vector Mask ----
bool maskFromTransparency(Doc& d, int layerIdx);
bool vectorMaskRevealAll(Doc& d, int layerIdx);
bool vectorMaskHideAll(Doc& d, int layerIdx);
bool deleteVectorMask(Layer& l);

// ---- Smart Objects ----
bool newSmartObjectViaCopy(Doc& d, int layerIdx);
bool resetSmartTransform(Doc& d, int layerIdx);
bool replaceSmartContents(Doc& d, int layerIdx, const std::string& filePath, std::string& err);
bool exportSmartContents(const Layer& l, const std::string& filePath, std::string& err);
bool updateModifiedSmartContent(Doc& d, int layerIdx, std::string& err);
bool embedLinkedSmartObject(Layer& l);
bool convertSmartToLinked(Layer& l, const std::string& filePath, std::string& err);
bool convertSmartToLayers(Doc& d, int layerIdx);

// ---- Arrange / Combine Shapes ----
bool arrangeBringToFront(Doc& d, int idx);
bool arrangeSendToBack(Doc& d, int idx);
bool arrangeReverse(Doc& d, const std::vector<int>& indices);
bool combineShapeLayers(Doc& d, const std::vector<int>& indices, PathOp op);
bool mergeShapeComponents(Doc& d, const std::vector<int>& indices, double tolerance = 0.5);

// ---- Align & Distribute (after PhotoCraft layer_multi_cmds/align.rs) ----
enum AlignEdge {
    ALIGN_TOP = 0, ALIGN_VCENTER, ALIGN_BOTTOM,
    ALIGN_LEFT, ALIGN_HCENTER, ALIGN_RIGHT
};
enum AlignTarget { ALIGN_AUTO = 0, ALIGN_LAYERS, ALIGN_SELECTION, ALIGN_CANVAS };
enum DistributeKind {
    DIST_TOP = 0, DIST_VCENTER, DIST_BOTTOM,
    DIST_LEFT, DIST_HCENTER, DIST_RIGHT,
    DIST_HORIZONTALLY, DIST_VERTICALLY
};
int alignLayers(Doc& d, const std::vector<int>& indices, AlignEdge edge, AlignTarget to = ALIGN_AUTO);
int distributeLayers(Doc& d, const std::vector<int>& indices, DistributeKind kind);

// ---- Link Layers ----
bool toggleLinkLayers(Doc& d, const std::vector<int>& indices);
std::vector<int> selectLinkedLayers(const Doc& d, const std::vector<int>& indices);

// ---- Matting (after PhotoCraft layer_menu_cmds.rs & algo/src/matting.rs) ----
void defringeImage(Image& img, int width);
void removeMatte(Image& img, bool white);
void colorDecontaminate(Image& img, float radius, float amount);

} // namespace MenuLayer
