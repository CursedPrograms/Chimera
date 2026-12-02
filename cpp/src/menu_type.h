// Chimera - Type menu commands and algorithms, after PhotoCraft
// (crates/engine/src/cmd/type_extra_cmds.rs, type_cmds.rs).
#pragma once
#include "doc.h"
#include <string>
#include <vector>

namespace MenuType {

// Photoshop / PhotoCraft's Paste Lorem Ipsum filler (type_extra_cmds.rs LOREM_IPSUM)
extern const char* const LOREM_IPSUM;

// Trace active text layer into Document::workPath; returns number of subpaths.
int createWorkPathFromText(Doc& d, int layerIdx, double tolerance = 0.5);

// Convert active text layer into a SHAPE_PATH shape layer preserving its fill.
bool convertTextToShape(Doc& d, int layerIdx, double tolerance = 0.5);

// Convert point text <-> paragraph text box.
bool convertToParagraphText(Doc& d, int layerIdx);
bool convertToPointText(Doc& d, int layerIdx);

// Paste Lorem Ipsum into active text layer, or create a paragraph box layer if none active.
bool pasteLoremIpsum(Doc& d, const float color[3], bool forceNew = false);

// Re-render all text layers in the document; returns count updated.
int updateAllTextLayers(Doc& d);

// Find missing font paths referenced by any text layer or run in the document.
std::vector<std::string> findMissingFonts(const Doc& d);

// Replace missing fonts across all text layers with `replacementFont` (empty => defaultFont()).
int replaceMissingFonts(Doc& d, const std::string& replacementFont = "");

// Save & load default type style preferences.
struct DefaultTypeStyle {
    std::string font;
    float size = 48.0f;
    float leading = 1.2f;
    float tracking = 0.0f;
    int align = 0;
    bool vertical = false;
    int antiAlias = 4; // TextAntiAlias::Smooth
};
DefaultTypeStyle captureTypeStyle(const Text& tx);
void applyTypeStyle(Text& tx, const DefaultTypeStyle& s);
bool saveDefaultTypeStyle(const DefaultTypeStyle& s, const std::string& path);
bool loadDefaultTypeStyle(DefaultTypeStyle& s, const std::string& path);

} // namespace MenuType
